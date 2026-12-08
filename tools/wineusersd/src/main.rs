// wineusersd — merged-root guard daemon (root).
//
// Responsibilities:
//   1. /users is owned by root and mode 0755 (root writable, others read-only).
//      Non-root wine processes ask this daemon (over a Unix socket, after the
//      user consents via rustUAC in their own graphical session) to create
//      their profile symlink as root.
//   2. Windows protected directories (/Program Files, /Program Files (x86),
//      /ProgramData, /windows and sub-trees) are locked to root-owned 0755/0644
//      at startup. When a non-root process tries to write there and gets
//      EACCES, the Windows-side machinery (ntdll for wine programs, or the
//      fanotify monitor for native processes) pops rustUAC; on approval this
//      daemon RELAXES the specific path by granting a POSIX ACL for ONLY the
//      requesting uid (u:<uid>:rwx on dirs, u:<uid>:rw on files) — never
//      world-writable. The permission is reclaimed (ACL removed) as soon as the
//      write task finishes, or after a short TTL if the caller never reports
//      completion (native processes).
//   3. A fanotify monitor watches the protected directories for native (non-
//      wine) write attempts: it denies them (EACCES -> native program must use
//      sudo, or retry after the user approves a GUI UAC and the ACL opens),
//      and when the writing process has a graphical session it pops rustUAC.
//
// The daemon only ever acts as the privileged executor. Authorization of the
// requesting user is via SO_PEERCRED (kernel-reported uid, unspoofable) for the
// socket, and via the fanotify event pid -> uid for native writes. The Windows-
// side UAC prompt is popped by the wine process (which owns the user's
// DISPLAY), or by this daemon (as the user, with their DISPLAY) for native
// writes.

use std::collections::HashMap;
use std::fs;
use std::io::{Read, Write};
use std::os::unix::io::AsRawFd;
use std::os::unix::fs::PermissionsExt;
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::Path;
use std::process::Command;
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, Instant};

const SOCK_PATH: &str = "/tmp/.wineusersd.sock";
const USERS_DIR: &str = "/users";

// Windows protected directories (real merged-root paths). Kept root-owned and
// non-writable by ordinary users; writes there require UAC elevation.
const PROTECTED_DIRS: &[&str] = &[
    "/Program Files",
    "/Program Files (x86)",
    "/ProgramData",
    "/windows",
];

// How long an ACL-relaxed path stays open after UAC approval if the caller
// never explicitly reports completion (native writes). Wine programs report
// completion immediately via the `relock` command, so for them the window is
// effectively instant.
const RELAX_TTL: Duration = Duration::from_secs(30);

// path -> (expiry, uid). uid lets us reclaim exactly the right ACL entry and
// lets the fanotify monitor allow already-relaxed opens.
type RelaxMap = Arc<Mutex<HashMap<String, (Instant, u32)>>>;

fn ensure_users_dir() {
    let _ = fs::create_dir(USERS_DIR);
    let path = Path::new(USERS_DIR);
    let mut perms = fs::metadata(path).expect("cannot stat /users").permissions();
    perms.set_mode(0o755);
    fs::set_permissions(path, perms).expect("cannot chmod /users");
    unsafe {
        libc::chown(USERS_DIR.as_ptr() as *const i8, 0, 0);
    }
}

// Lock a directory tree to root-owned 0755, and regular files to 0644.
// We also strip any extended ACLs so the mode-based root-only perms are the
// only thing in effect. Symlinks are never followed/changed.
fn harden_path(p: &str) {
    let meta = match fs::symlink_metadata(p) {
        Ok(m) => m,
        Err(_) => return,
    };
    if meta.file_type().is_symlink() {
        return; // never re-permission a symlink target
    }
    unsafe {
        libc::chown(p.as_ptr() as *const i8, 0, 0);
    }
    let mut perms = meta.permissions();
    if meta.is_dir() {
        perms.set_mode(0o755);
    } else {
        perms.set_mode(0o644);
    }
    let _ = fs::set_permissions(p, perms);
    // Clear any leftover ACL entries (setfacl -b).
    let _ = std::process::Command::new("setfacl")
        .args(["-b", p])
        .stdin(std::process::Stdio::null())
        .stdout(std::process::Stdio::null())
        .stderr(std::process::Stdio::null())
        .status();

    // recurse into directories (bounded depth to avoid /proc etc.)
    if meta.is_dir() {
        if let Ok(entries) = fs::read_dir(p) {
            for e in entries.flatten() {
                let ep = e.path();
                let s = ep.to_string_lossy().into_owned();
                if s == "/windows/system32/config" {
                    continue;
                }
                if s.starts_with("/users/") {
                    continue; // user profiles are intentionally user-owned
                }
                harden_path(&s);
            }
        }
    }
}

fn harden_protected_dirs() {
    for d in PROTECTED_DIRS {
        if Path::new(d).exists() {
            harden_path(d);
        }
    }
}

// Re-lock the registry tree (C:\Windows\System32\config): dir 0755 root,
// hive files 0644 root. Called at startup and after profile creation.
fn harden_registry_dir() {
    let dir = "/windows/system32/config";
    let _ = fs::create_dir_all(dir);
    if let Ok(p) = Path::new(dir).metadata() {
        let mut perms = p.permissions();
        perms.set_mode(0o755);
        let _ = fs::set_permissions(dir, perms);
    }
    unsafe {
        libc::chown(dir.as_ptr() as *const i8, 0, 0);
    }
    for name in ["system.reg", "userdef.reg", "user.reg", "wine-users.map"] {
        let path = format!("{}/{}", dir, name);
        if Path::new(&path).exists() {
            if let Ok(meta) = Path::new(&path).metadata() {
                let mut perms = meta.permissions();
                perms.set_mode(0o644);
                let _ = fs::set_permissions(&path, perms);
            }
            unsafe {
                libc::chown(path.as_ptr() as *const i8, 0, 0);
            }
            let _ = std::process::Command::new("setfacl")
                .args(["-b", &path])
                .status();
        }
    }
}

// Returns (profile_path, home_path) for the requesting uid if the requested
// winname is allowed, otherwise None.
fn authorize(uid: u32, winname: &str) -> Option<(String, String)> {
    if uid == 0 {
        if winname != "Administrator" {
            return None;
        }
        return Some(("/users/Administrator".to_string(), "/root".to_string()));
    }
    let ent = unsafe {
        let p = libc::getpwuid(uid);
        if p.is_null() {
            return None;
        }
        let name = std::ffi::CStr::from_ptr((*p).pw_name).to_string_lossy().into_owned();
        let dir = std::ffi::CStr::from_ptr((*p).pw_dir).to_string_lossy().into_owned();
        (name, dir)
    };
    if winname != ent.0 {
        return None;
    }
    Some((format!("/users/{}", winname), ent.1))
}

fn make_symlink(link: &str, target: &str) {
    let meta = fs::symlink_metadata(link);
    let is_real_dir = meta.map(|m| m.is_dir() && !m.file_type().is_symlink()).unwrap_or(false);
    if is_real_dir {
        let _ = fs::remove_dir(link); // only succeeds if empty
    } else {
        let _ = fs::remove_file(link);
    }
    if std::os::unix::fs::symlink(target, link).is_err() {
        eprintln!("wineusersd: symlink failed {} -> {}", link, target);
    }
}

fn handle_client(mut stream: UnixStream, relax: RelaxMap) {
    let uid = unsafe {
        let mut ucred = libc::ucred { pid: 0, uid: 0, gid: 0 };
        let mut len = std::mem::size_of::<libc::ucred>() as libc::socklen_t;
        let fd = stream.as_raw_fd();
        if libc::getsockopt(
            fd, libc::SOL_SOCKET, libc::SO_PEERCRED,
            &mut ucred as *mut libc::ucred as *mut libc::c_void, &mut len,
        ) != 0
        {
            return;
        }
        ucred.uid
    };

    let mut buf = [0u8; 4096];
    let n = match stream.read(&mut buf) {
        Ok(n) if n > 0 => n,
        _ => return,
    };
    let msg = String::from_utf8_lossy(&buf[..n]);
    let line = msg.trim_end().trim_matches('\0');
    if line.is_empty() {
        let _ = stream.write_all(b"DENY\n");
        return;
    }

    // Command forms:
    //   "mount\t<winname>"        -> create profile symlink as root
    //   "relax\t<abs-path>"       -> grant ACL u:<uid>:rwx/rw for RELAX_TTL
    //   "relock\t<abs-path>"      -> immediately reclaim the ACL for <uid>
    //   "public"                  -> create C:\users\Public symlink as root
    let mut parts = line.splitn(2, '\t');
    let cmd = parts.next().unwrap_or("");
    let arg = parts.next().unwrap_or("").to_string();

    match cmd {
        "mount" => {
            let winname = arg.trim();
            if winname.is_empty() || winname.contains('/') {
                let _ = stream.write_all(b"DENY\n");
                return;
            }
            let (profile, home) = match authorize(uid, winname) {
                Some(v) => v,
                None => {
                    let _ = stream.write_all(b"DENY\n");
                    return;
                }
            };
            make_symlink(&profile, &home);
            let profile_is_symlink = fs::symlink_metadata(&profile)
                .map(|m| m.file_type().is_symlink())
                .unwrap_or(false);
            if !profile_is_symlink {
                for sub in [
                    "Desktop", "Documents", "Pictures", "Music", "Videos",
                    "Downloads", "Templates",
                ] {
                    let target = format!("{}/{}", home, sub);
                    if Path::new(&target).is_dir() {
                        make_symlink(&format!("{}/{}", profile, sub), &target);
                    }
                }
            }
            let _ = stream.write_all(b"OK\n");
            harden_registry_dir();
        }
        "relax" => {
            // Grant a POSIX ACL for the requesting uid (never world-writable).
            let path = arg.trim();
            if path.is_empty() || !is_protected_descendant(path) {
                let _ = stream.write_all(b"DENY\n");
                return;
            }
            relax_for_uid(path, uid);
            relax.lock().unwrap().insert(path.to_string(), (Instant::now() + RELAX_TTL, uid));
            let _ = stream.write_all(b"OK\n");
        }
        "relock" => {
            // Immediately reclaim the ACL granted to <uid> on <path> (and its
            // parent, which is what actually got the dir ACL for creation).
            let path = arg.trim();
            reclaim_for_uid(path, uid);
            relax.lock().unwrap().remove(path);
            let _ = stream.write_all(b"OK\n");
        }
        "public" => {
            let public_linux = "/var/wine-public";
            let _ = fs::create_dir_all(public_linux);
            unsafe {
                libc::chown(public_linux.as_ptr() as *const i8, 0, 0);
            }
            make_symlink("/users/Public", public_linux);
            let profile_is_symlink = fs::symlink_metadata("/users/Public")
                .map(|m| m.file_type().is_symlink())
                .unwrap_or(false);
            if !profile_is_symlink {
                for sub in [
                    "Desktop", "Documents", "Pictures", "Music", "Videos",
                    "Downloads", "Templates", "Public",
                ] {
                    let target = format!("{}/{}", public_linux, sub);
                    if Path::new(&target).is_dir() {
                        make_symlink(&format!("/users/Public/{}", sub), &target);
                    }
                }
            }
            let _ = stream.write_all(b"OK\n");
        }
        _ => {
            let _ = stream.write_all(b"DENY\n");
        }
    }
}

// True if `p` is inside one of PROTECTED_DIRS (or equal to one).
fn is_protected_descendant(p: &str) -> bool {
    if PROTECTED_DIRS.contains(&p) {
        return true;
    }
    PROTECTED_DIRS.iter().any(|d| p.starts_with(&format!("{}/", d)))
}

// Grant a POSIX ACL for `uid` on `path` and (if it is or would be created
// inside) its parent directory, so a write / file-creation by that uid
// succeeds. Directories get rwx, regular files rw. Never world-writable.
fn relax_for_uid(path: &str, uid: u32) {
    let spec = format!("u:{}:rw", uid);
    let dir_spec = format!("u:{}:rwx", uid);
    // If the file exists, grant on it; always grant on the parent dir so the
    // file can be created/renamed there.
    if Path::new(path).exists() {
        let _ = std::process::Command::new("setfacl")
            .args(["-m", &spec, path])
            .stdin(std::process::Stdio::null())
            .stdout(std::process::Stdio::null())
            .stderr(std::process::Stdio::null())
            .status();
    }
    if let Some(parent) = Path::new(path).parent() {
        let ps = parent.to_string_lossy().into_owned();
        if !ps.is_empty() && is_protected_descendant(&ps) {
            let _ = std::process::Command::new("setfacl")
                .args(["-m", &dir_spec, &ps])
                .stdin(std::process::Stdio::null())
                .stdout(std::process::Stdio::null())
                .stderr(std::process::Stdio::null())
                .status();
        }
    } else if is_protected_descendant(path) {
        let _ = std::process::Command::new("setfacl")
            .args(["-m", &dir_spec, path])
            .stdin(std::process::Stdio::null())
            .stdout(std::process::Stdio::null())
            .stderr(std::process::Stdio::null())
            .status();
    }
}

// Remove the ACL entry for `uid` on `path` and its parent (reclaim). The
// directory reverts to mode-based root-only perms (no ACL).
fn reclaim_for_uid(path: &str, uid: u32) {
    let spec = format!("u:{}", uid);
    let _ = std::process::Command::new("setfacl")
        .args(["-x", &spec, path])
        .stdin(std::process::Stdio::null())
        .stdout(std::process::Stdio::null())
        .stderr(std::process::Stdio::null())
        .status();
    if let Some(parent) = Path::new(path).parent() {
        let ps = parent.to_string_lossy().into_owned();
        if !ps.is_empty() {
            let _ = std::process::Command::new("setfacl")
                .args(["-x", &spec, &ps])
                .stdin(std::process::Stdio::null())
                .stdout(std::process::Stdio::null())
                .stderr(std::process::Stdio::null())
                .status();
        }
    }
}

// Reaper: reclaim ACLs on expired relaxed paths (paths whose writer never
// reported completion, e.g. native processes).
fn reaper(relax: RelaxMap) {
    loop {
        thread::sleep(Duration::from_secs(5));
        let now = Instant::now();
        let expired: Vec<(String, u32)> = {
            let m = relax.lock().unwrap();
            m.iter()
                .filter(|(_, &(exp, _))| exp <= now)
                .map(|(k, &(_, uid))| (k.clone(), uid))
                .collect()
        };
        for (path, uid) in expired {
            reclaim_for_uid(&path, uid);
            relax.lock().unwrap().remove(&path);
            eprintln!("wineusersd: re-locked {}", path);
        }
    }
}

// ---------------------------------------------------------------------------
// fanotify monitor: catch native (non-wine) write attempts to protected dirs.
// ---------------------------------------------------------------------------

#[cfg(target_os = "linux")]
fn fanotify_monitor(relax: RelaxMap) {
    let fd = unsafe { libc::fanotify_init(libc::FAN_CLOEXEC | libc::FAN_NONBLOCK, libc::O_RDONLY as u32) };
    if fd < 0 {
        eprintln!("wineusersd: fanotify_init failed ({}); native-write UAC disabled", std::io::Error::last_os_error());
        return;
    }
    for d in PROTECTED_DIRS {
        let cpath = std::ffi::CString::new(*d).unwrap();
        // FAN_OPEN_PERM fires on every open; we decide ALLOW/DENY. Try a
        // recursive directory mark first; if the kernel rejects directory
        // marks (e.g. some WSL2 builds), fall back to a mount mark on "/".
        let r = unsafe {
            libc::fanotify_mark(
                fd,
                libc::FAN_MARK_ADD,
                libc::FAN_OPEN_PERM,
                libc::AT_FDCWD,
                cpath.as_ptr(),
            )
        };
        if r != 0 {
            // Directory marks unsupported on this kernel. A mount mark on "/"
            // would catch native writes but generates an event for EVERY open
            // systemwide (and blocks each until we respond) — only enable it
            // when explicitly opted in, to avoid stalling the whole system.
            if std::env::var("WINEUSERSD_FANOTIFY_MOUNT").is_ok() {
                let croot = std::ffi::CString::new("/").unwrap();
                let r2 = unsafe {
                    libc::fanotify_mark(
                        fd,
                        libc::FAN_MARK_ADD | libc::FAN_MARK_MOUNT,
                        libc::FAN_OPEN_PERM,
                        libc::AT_FDCWD,
                        croot.as_ptr(),
                    )
                };
                if r2 != 0 {
                    eprintln!("wineusersd: fanotify mount mark failed ({}); native-write UAC disabled", std::io::Error::last_os_error());
                    return;
                } else {
                    eprintln!("wineusersd: fanotify using mount mark on / (opt-in)");
                    break; // one mount mark covers everything
                }
            } else {
                eprintln!("wineusersd: fanotify directory marks unsupported; native-write UAC disabled (set WINEUSERSD_FANOTIFY_MOUNT=1 to enable mount-mark monitoring)");
                return;
            }
        }
    }

    thread::spawn(move || {
        let mut buf = vec![0u8; 4096];
        loop {
            let n = unsafe { libc::read(fd, buf.as_mut_ptr() as *mut libc::c_void, buf.len()) };
            if n <= 0 {
                thread::sleep(Duration::from_millis(50));
                continue;
            }
            let mut off: usize = 0;
            while off + std::mem::size_of::<libc::fanotify_event_metadata>() <= n as usize {
                let ev: &libc::fanotify_event_metadata =
                    unsafe { &*(buf.as_ptr().add(off) as *const libc::fanotify_event_metadata) };
                if ev.event_len == 0 {
                    break;
                }
                if (ev.mask & libc::FAN_OPEN_PERM) != 0 {
                    handle_fanotify_event(fd, ev, ev.pid as i32, relax.clone());
                }
                off += ev.event_len as usize;
            }
        }
    });
    eprintln!("wineusersd: fanotify monitor active on protected dirs");
}

#[cfg(target_os = "linux")]
fn handle_fanotify_event(fd: i32, ev: &libc::fanotify_event_metadata, pid: i32, relax: RelaxMap) {
    // Resolve the writing uid from the event pid.
    let uid = pid_uid(pid);
    let is_write = {
        if ev.fd >= 0 {
            let fl = unsafe { libc::fcntl(ev.fd, libc::F_GETFL) };
            (fl & libc::O_ACCMODE) != libc::O_RDONLY
        } else {
            false
        }
    };
    // Default: allow.
    let mut response = libc::FAN_ALLOW;
    if uid != 0 && is_write {
        // Determine the path of the opened file (best effort).
        let path = fd_path(ev.fd);
        let relaxed = match path {
            Some(ref p) => {
                let m = relax.lock().unwrap();
                m.contains_key(p)
                    || m.contains_key(&parent_of(p))
            }
            None => false,
        };
        if !relaxed {
            // Deny the open -> the native program gets EACCES. If the program
            // has a graphical session, pop a UAC; on approval we grant an ACL
            // so a retry succeeds. If no DISPLAY (terminal), just deny so the
            // user sees "permission denied" and must use sudo.
            response = libc::FAN_DENY;
            if let Some(p) = path.clone() {
                if let Some(display) = display_of(pid) {
                    let relax2 = relax.clone();
                    let user = uid_name(uid);
                    thread::spawn(move || {
                        let uac = Command::new("runuser")
                            .args(["-u", &user, "--"])
                            .arg("/usr/local/bin/wineuac")
                            .arg(&p)
                            .arg("修改受保护的 Windows 目录")
                            .env("DISPLAY", &display)
                            .env("XAUTHORITY", format!("/home/{}/.Xauthority", user))
                            .stdin(std::process::Stdio::null())
                            .stdout(std::process::Stdio::null())
                            .stderr(std::process::Stdio::null())
                            .status();
                        if uac.map(|s| s.success()).unwrap_or(false) {
                            relax_for_uid(&p, uid);
                            relax2.lock().unwrap().insert(p, (Instant::now() + RELAX_TTL, uid));
                        }
                    });
                }
            }
        }
    }
    // Write the response.
    if ev.fd >= 0 {
        unsafe { libc::close(ev.fd); }
    }
    let resp = libc::fanotify_response {
        fd: ev.fd,
        response: response as u32,
    };
    unsafe {
        libc::write(
            fd,
            &resp as *const libc::fanotify_response as *const libc::c_void,
            std::mem::size_of::<libc::fanotify_response>(),
        );
    }
}

#[cfg(target_os = "linux")]
fn fd_path(fd: i32) -> Option<String> {
    let link = format!("/proc/self/fd/{}", fd);
    std::fs::read_link(link).ok().map(|p| p.to_string_lossy().into_owned())
}

#[cfg(target_os = "linux")]
fn parent_of(p: &str) -> String {
    Path::new(p).parent().map(|x| x.to_string_lossy().into_owned()).unwrap_or_default()
}

#[cfg(target_os = "linux")]
fn pid_uid(pid: i32) -> u32 {
    if pid <= 0 {
        return 0;
    }
    let status = format!("/proc/{}/status", pid);
    if let Ok(s) = std::fs::read_to_string(status) {
        for line in s.lines() {
            if line.starts_with("Uid:") {
                // Uid:	real	effective	saved	set
                let mut it = line.split_whitespace();
                let _ = it.next();
                if let Some(u) = it.next() {
                    return u.parse().unwrap_or(0);
                }
            }
        }
    }
    0
}

#[cfg(target_os = "linux")]
fn uid_name(uid: u32) -> String {
    unsafe {
        let p = libc::getpwuid(uid);
        if p.is_null() {
            return uid.to_string();
        }
        std::ffi::CStr::from_ptr((*p).pw_name).to_string_lossy().into_owned()
    }
}

#[cfg(target_os = "linux")]
fn display_of(pid: i32) -> Option<String> {
    if pid <= 0 {
        return None;
    }
    let envlink = format!("/proc/{}/environ", pid);
    if let Ok(bytes) = std::fs::read(envlink) {
        for kv in bytes.split(|&b| b == 0) {
            if let Ok(s) = std::str::from_utf8(kv) {
                if let Some(v) = s.strip_prefix("DISPLAY=") {
                    if !v.is_empty() {
                        return Some(v.to_string());
                    }
                }
            }
        }
    }
    None
}

#[cfg(not(target_os = "linux"))]
fn fanotify_monitor(_relax: RelaxMap) {}

fn main() {
    if unsafe { libc::getuid() } != 0 {
        eprintln!("wineusersd: must run as root");
        std::process::exit(1);
    }
    // setfacl is required for per-user ACL relaxation.
    if std::process::Command::new("setfacl")
        .arg("--version")
        .stdin(std::process::Stdio::null())
        .stdout(std::process::Stdio::null())
        .stderr(std::process::Stdio::null())
        .status()
        .is_err()
    {
        eprintln!("wineusersd: setfacl not found; install the 'acl' package");
        std::process::exit(1);
    }

    ensure_users_dir();
    harden_registry_dir();
    harden_protected_dirs();

    let relax: RelaxMap = Arc::new(Mutex::new(HashMap::new()));
    let relax2 = relax.clone();
    thread::spawn(move || reaper(relax2));

    // Native-write monitor (best effort; skipped if fanotify unavailable).
    #[cfg(target_os = "linux")]
    fanotify_monitor(relax.clone());

    let _ = fs::remove_file(SOCK_PATH);
    let listener = UnixListener::bind(SOCK_PATH).expect("cannot bind socket");
    {
        let mut perms = fs::metadata(SOCK_PATH).expect("stat socket").permissions();
        perms.set_mode(0o666);
        fs::set_permissions(SOCK_PATH, perms).expect("chmod socket");
    }

    for stream in listener.incoming() {
        if let Ok(s) = stream {
            let relax = relax.clone();
            handle_client(s, relax);
        }
    }
}
