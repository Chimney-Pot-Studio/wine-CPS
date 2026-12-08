// wineuac — Rust UAC simulator for Wine merged-root mode.
//
// This program mimics the Windows User Account Control (UAC) prompt and
// bridges it to the Unix `sudo` mechanism. It is spawned by Wine's ntdll
// when a Windows program requests elevation (requestedExecutionLevel
// requireAdministrator / highestAvailable) or when a write to a protected
// Windows directory is attempted.
//
// Security model (per project policy):
//   * The sudo password is ALWAYS required, every time — there is no NOPASSWD
//     shortcut. Even users with NOPASSWD sudoers entries are prompted and
//     their password is verified via `sudo -S -v`.
//   * Root runs directly without a prompt.
//
// Exit codes:
//   0  -> user approved and the password verified
//   1  -> user cancelled the prompt (denied elevation)
//   2  -> internal / environment error (e.g. no DISPLAY and no zenity)
//
// Protocol (arguments passed by Wine loader.c):
//   wineuac <exe_path> [program_display_name]

use std::fs;
use std::io::{Read, Write};
use std::os::unix::fs::MetadataExt;
use std::os::unix::io::FromRawFd;
use std::process::Command;

const YES: i32 = 0;
const NO: i32 = 1;

/* The password the user typed in the GUI dialog, stashed so main() can
 * export it on an inherited fd for Wine's sudo re-exec. */
thread_local! {
    static APPROVED_PASSWORD: std::cell::RefCell<Option<String>> =
        const { std::cell::RefCell::new(None) };
}


/* ------------------------------------------------------------------ *
 * Non-interactive password channel.
 *
 * WINE_UAC_PASSWORD_FD points at an inherited file descriptor holding the
 * sudo password (one line, no trailing newline required).  The descriptor
 * must be owned by the current user and have no group/other permissions.
 * ------------------------------------------------------------------ */

fn read_password_from_fd() -> Option<String> {
    let raw = std::env::var("WINE_UAC_PASSWORD_FD").ok()?;
    let fd: i32 = raw.trim().parse().ok()?;
    if fd < 0 || fd > 1024 {
        return None;
    }

    // Validate the fd: it must be a regular file owned by us, mode 0600/0400.
    let meta = fs::metadata(&format!("/proc/self/fd/{}", fd)).ok()?;
    if !meta.file_type().is_file() {
        eprintln!("wineuac: WINE_UAC_PASSWORD_FD={} is not a regular file", fd);
        return None;
    }
    let uid = unsafe { libc::geteuid() };
    if meta.uid() != uid {
        eprintln!("wineuac: WINE_UAC_PASSWORD_FD={} is not owned by uid {}", fd, uid);
        return None;
    }
    if meta.mode() & 0o077 != 0 {
        eprintln!(
            "wineuac: WINE_UAC_PASSWORD_FD={} has insecure permissions {:o}",
            fd,
            meta.mode() & 0o777
        );
        return None;
    }

    let mut file = unsafe { fs::File::from_raw_fd(fd) };
    let mut buf = Vec::new();
    if file.read_to_end(&mut buf).is_err() {
        eprintln!("wineuac: failed to read password from fd {}", fd);
        return None;
    }
    // Do not close the descriptor we inherited.
    std::mem::forget(file);

    let text = String::from_utf8_lossy(&buf);
    Some(text.trim_end_matches(['\r', '\n']).to_string())
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let exe = args.get(1).map(|s| s.as_str()).unwrap_or("this program");
    let program = args.get(2).map(|s| s.as_str()).unwrap_or(exe);
    let kind = match args.get(3).map(|s| s.as_str()).unwrap_or("elevate") {
        "user-profile" => PromptKind::UserProfile,
        "protected-dir" => PromptKind::ProtectedDir,
        "registry" => PromptKind::Registry,
        _ => PromptKind::Elevation,
    };

    // Determine the Unix user / sudo situation up front.
    let uid = unsafe { libc::getuid() };
    let is_root = uid == 0;

    // We no longer short-circuit on NOPASSWD: the password is always required.
    // (We still probe sudo just to pick a friendlier hint, but the password is
    // always collected and verified via `sudo -S -v`.)

    // Non-interactive channel: a password was handed to us on an inherited
    // file descriptor, so there is no need for a GUI dialog at all.
    if let Some(pw) = read_password_from_fd() {
        if check_sudo_password(&pw) {
            std::process::exit(YES);
        }
        eprintln!("wineuac: the supplied sudo password was rejected");
        std::process::exit(NO);
    }

    let decision = if is_root {
        // Root user: run directly, no prompt.
        Some(Decision::Allow)
    } else {
        // Ordinary user: always show the prompt and verify the sudo password.
        Some(gui_prompt(program, exe, kind))
    };

    match decision {
        Some(Decision::Allow) => {
            /* The password was already written into the descriptor Wine
             * created for us before spawning this process, so Wine's
             * `sudo -S` re-exec can authenticate without a terminal. */
            if let Some(pw) = APPROVED_PASSWORD.with(|p| p.borrow_mut().take()) {
                if !write_password_out(&pw) {
                    eprintln!(
                        "wineuac: no WINE_UAC_PASSWORD_OUT descriptor; \
                         Wine's sudo re-exec will need a terminal"
                    );
                }
            }
            std::process::exit(YES);
        }
        Some(Decision::Deny) | None => std::process::exit(NO),
    }
}

enum Decision {
    Allow,
    Deny,
}

/* Write the verified password into the descriptor Wine handed us.
 *
 * Why: after wineuac approves an elevation, Wine's ntdll re-execs the whole
 * loader under `sudo -S`.  The password must therefore reach ntdll, but a
 * child can never push an fd to its parent - so ntdll creates the descriptor
 * BEFORE spawning us and passes it as WINE_UAC_PASSWORD_OUT.  We write the
 * password into it, ntdll adopts it as WINE_UAC_PASSWORD_FD, and `sudo -S`
 * reads it from stdin without needing a terminal.
 *
 * Without this the GUI path had no way to authenticate the sudo re-exec:
 * sudo aborted with "a terminal is required to read the password" and the
 * elevation silently died right after the user approved it.
 */
fn write_password_out(pw: &str) -> bool {
    let raw = match std::env::var("WINE_UAC_PASSWORD_OUT") {
        Ok(v) => v,
        Err(_) => return false,
    };
    let fd: i32 = match raw.trim().parse() {
        Ok(v) => v,
        Err(_) => return false,
    };
    if fd < 0 || fd > 1024 {
        return false;
    }
    unsafe {
        let n = libc::write(fd, pw.as_ptr() as *const libc::c_void, pw.len());
        if n < 0 {
            return false;
        }
        // Rewind so ntdll's reader starts at the beginning of the password.
        libc::lseek(fd, 0, libc::SEEK_SET);
    }
    true
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum PromptKind {
    /// A program asked for administrator rights (requireAdministrator).
    Elevation,
    /// Wine needs to create the per-user profile folders.
    UserProfile,
    /// Wine needs to write into a protected Windows directory.
    ProtectedDir,
    /// Wine needs to modify the root-owned registry.
    Registry,
}

impl PromptKind {
    fn needs_password(self) -> bool {
        // Every consent type may end up performing a privileged operation, so
        // always collect and verify the sudo password.
        true
    }

    fn title(self) -> &'static str {
        match self {
            PromptKind::Elevation => "Do you want to allow this app to make changes to your device?",
            PromptKind::UserProfile => "Wine needs to create your user profile folders.",
            PromptKind::ProtectedDir => "Wine needs to modify a protected Windows directory.",
            PromptKind::Registry => "Wine needs to modify the Windows registry.",
        }
    }

    fn explain(self, program: &str, _exe: &str) -> String {
        match self {
            PromptKind::Elevation => format!(
                "{}\n\nThis action requires administrator privileges.\nEnter your sudo password to continue.",
                program
            ),
            PromptKind::UserProfile => format!(
                "{}\n\nThe following folders will be linked to your Linux home directory:\nDesktop, Documents, Pictures, Music, Videos, Downloads, Templates.\n\nThis action requires administrator privileges.\nEnter your sudo password to continue.",
                program
            ),
            PromptKind::ProtectedDir => format!(
                "{}\n\nThis action modifies a protected Windows directory and requires administrator privileges.\nEnter your sudo password to continue.",
                program
            ),
            PromptKind::Registry => format!(
                "{}\n\nThis action modifies the Windows registry and requires administrator privileges.\nEnter your sudo password to continue.",
                program
            ),
        }
    }
}

fn gui_prompt(program: &str, exe: &str, kind: PromptKind) -> Decision {
    // Prefer a native GTK3 dialog. Fall back to zenity if GTK init fails
    // (e.g. no DISPLAY at all -> try zenity which may use wayland/x11).
    match gtk_prompt(program, exe, kind) {
        Some(d) => d,
        None => zenity_prompt(program, exe, kind),
    }
}

/// Apply a CSS stylesheet to the given widget (GTK3 CSS provider).
fn apply_css(widget: &impl gtk::prelude::WidgetExt, css: &str) {
    use gtk::prelude::*;
    let provider = gtk::CssProvider::new();
    provider
        .load_from_data(css.as_bytes())
        .expect("invalid CSS");
    let screen = gtk::gdk::Screen::default().expect("no default screen");
    gtk::StyleContext::add_provider_for_screen(
        &screen,
        &provider,
        gtk::STYLE_PROVIDER_PRIORITY_APPLICATION,
    );
    widget.style_context().add_provider(
        &provider,
        gtk::STYLE_PROVIDER_PRIORITY_APPLICATION,
    );
}

/// Make a top-level window truly transparent-capable (needs a compositor /
/// rgba visual so rgba() backgrounds actually show through).
fn make_transparent(win: &gtk::Window) {
    use gtk::prelude::*;
    win.set_app_paintable(true);
    if let Some(screen) = gtk::prelude::GtkWindowExt::screen(win) {
        if let Some(vis) = screen.rgba_visual() {
            win.set_visual(Some(&vis));
        }
    }
}

fn gtk_prompt(program: &str, exe: &str, kind: PromptKind) -> Option<Decision> {
    use gtk::prelude::*;

    // If no display is available GTK cannot show a dialog; bail so the caller
    // can fall back to zenity (which may use wayland/x11) or ultimately deny.
    if std::env::var("DISPLAY").is_err() && std::env::var("WAYLAND_DISPLAY").is_err() {
        return None;
    }
    if gtk::init().is_err() {
        return None;
    }

    let kind = std::rc::Rc::new(kind);
    let program = program.to_string();
    let exe = exe.to_string();

    let (tx, rx) = std::sync::mpsc::channel::<Decision>();

    {
        let kind = kind.clone();
        let program = program.clone();
        let exe = exe.clone();
        let tx = tx.clone();

        // --- Semi-transparent black overlay (dim the desktop behind UAC) ---
        let overlay = gtk::Window::new(gtk::WindowType::Toplevel);
        overlay.set_title("");
        overlay.set_decorated(false);
        overlay.set_skip_taskbar_hint(true);
        overlay.set_skip_pager_hint(true);
        overlay.set_keep_below(true);
        overlay.set_type_hint(gtk::gdk::WindowTypeHint::Notification);
        overlay.set_decorated(false);
        overlay.set_resizable(false);
        /* Purely decorative: it must never eat the dialog's input events.
         * WSLg's compositor gives the X focus to this window (it is mapped
         * first and covers the screen), which froze the real dialog. Making
         * it override-redirect takes it out of focus/activation entirely. */
        overlay.set_sensitive(false);
        overlay.set_accept_focus(false);
        overlay.set_focus_on_map(false);
        overlay.set_skip_taskbar_hint(true);
        overlay.set_skip_pager_hint(true);
        /* set_sensitive(false) only disables the *widget*; the GdkWindow
         * underneath still owns an input region covering the whole screen,
         * so the pointer events meant for the dialog were swallowed here.
         * Emptying the input region makes the X server itself skip it. */
        {
            if let Some(win) = overlay.window() {
                let empty = gtk::gdk::cairo::Region::create();
                win.input_shape_combine_region(&empty, 0, 0);
            }
        }
        // Size the overlay to cover the whole primary monitor.
        {
            use gtk::prelude::*;
            if let Some(screen) = gtk::prelude::GtkWindowExt::screen(&overlay) {
                let display = screen.display();
                let mon = display.primary_monitor();
                let geom = match &mon {
                    Some(m) => m.geometry(),
                    None => gtk::gdk::Rectangle::new(0, 0, 1280, 1024),
                };
                overlay.set_default_size(geom.width(), geom.height());
                overlay.move_(geom.x(), geom.y());
            } else {
                overlay.set_default_size(1280, 1024);
            }
        }
        make_transparent(&overlay);
        apply_css(
            &overlay,
            ".uac-overlay { background-color: rgba(0, 0, 0, 0.5); border-radius: 0; }",
        );
        overlay.style_context().add_class("uac-overlay");

        // --- The UAC dialog window (sharp corners, centered) ---
        let win = gtk::Window::new(gtk::WindowType::Toplevel);
        win.set_title("User Account Control");
        win.set_decorated(false); // draw our own title bar -> no theme rounded corners
        win.set_resizable(false);
        win.set_keep_above(true);
        win.set_type_hint(gtk::gdk::WindowTypeHint::Dialog);
        win.set_default_size(460, 220);

        apply_css(
            &win,
            "window.uac-dialog {
                 background-color: #f0f0f0;
                 border-radius: 0;          /* no rounded corners */
                 border: 1px solid #9a9a9a;
             }
             .uac-title { font-weight: bold; font-size: 15px; }
             .uac-info  { font-size: 12px; color: #333333; }
             .uac-hint  { font-size: 11px; color: #666666; }
             .uac-bar   { background-color: #1e6fb8; }
             button     { border-radius: 0; padding: 6px 18px; }",
        );
        win.style_context().add_class("uac-dialog");

        let vbox = gtk::Box::new(gtk::Orientation::Vertical, 0);
        vbox.set_margin_start(0);
        vbox.set_margin_end(0);
        vbox.set_margin_top(0);
        vbox.set_margin_bottom(0);

        // blue top accent bar
        let bar = gtk::Box::new(gtk::Orientation::Horizontal, 0);
        bar.set_size_request(-1, 6);
        bar.style_context().add_class("uac-bar");
        vbox.pack_start(&bar, false, false, 0);

        let body = gtk::Box::new(gtk::Orientation::Vertical, 10);
        body.set_margin_start(18);
        body.set_margin_end(18);
        body.set_margin_top(16);
        body.set_margin_bottom(16);

        // Icon + title row
        let title = gtk::Label::new(None);
        title.set_line_wrap(true);
        title.set_xalign(0.0);
        title.set_markup(&format!(
            "<b><span size='large'>{}</span></b>",
            html_escape(kind.title())
        ));
        title.style_context().add_class("uac-title");
        body.pack_start(&title, false, false, 0);

        let info = gtk::Label::new(None);
        info.set_line_wrap(true);
        info.set_xalign(0.0);
        let shown = if program != exe {
            format!("Program: {}\nPath: {}", program, exe)
        } else {
            format!("Program: {}", program)
        };
        info.set_markup(&format!(
            "<span size='small'>{}</span>",
            html_escape(&shown)
        ));
        info.style_context().add_class("uac-info");
        body.pack_start(&info, false, false, 0);

        let hint = kind.explain(&program, &exe);
        let h = gtk::Label::new(Some(hint.as_str()));
        h.set_line_wrap(true);
        h.set_xalign(0.0);
        h.set_markup(&format!(
            "<span size='small' color='#555555'>{}</span>",
            html_escape(&hint)
        ));
        h.style_context().add_class("uac-hint");
        body.pack_start(&h, false, false, 0);

        // Password entry (only for Password kind)
        let entry = gtk::Entry::new();
        if kind.needs_password() {
            entry.set_visibility(false);
            entry.set_input_purpose(gtk::InputPurpose::Password);
            entry.set_placeholder_text(Some("sudo password"));
            entry.set_activates_default(true);
            body.pack_start(&entry, false, false, 0);
        }

        // Buttons
        let btnbox = gtk::Box::new(gtk::Orientation::Horizontal, 8);
        btnbox.set_homogeneous(false);
        btnbox.set_halign(gtk::Align::End);
        let yes = gtk::Button::with_label("Yes");
        let no = gtk::Button::with_label("No");
        yes.set_can_default(true);
        btnbox.pack_end(&yes, false, false, 0);
        btnbox.pack_end(&no, false, false, 0);
        body.pack_start(&btnbox, false, false, 0);

        vbox.pack_start(&body, false, false, 0);
        win.add(&vbox);
        win.set_default(Some(&yes));
         /* The event mask must be applied BEFORE show_all().  GTK ignores
          * add_events() once a window is mapped, which is why ButtonPress
          * events never reached this window at all. */
         win.add_events(gtk::gdk::EventMask::BUTTON_PRESS_MASK
                        | gtk::gdk::EventMask::BUTTON_RELEASE_MASK
                        | gtk::gdk::EventMask::KEY_PRESS_MASK);

        // Center the dialog on the primary monitor (reliable: compute after
        // the window is realized so we know its real allocated size).
        win.connect_realize(move |w| {
            use gtk::prelude::*;
            let screen = match gtk::prelude::GtkWindowExt::screen(w) {
                Some(s) => s,
                None => return,
            };
            let display = screen.display();
            let mon = display.primary_monitor();
            let geom = match &mon {
                Some(m) => m.geometry(),
                None => gtk::gdk::Rectangle::new(0, 0, 800, 600),
            };
            let (ww, wh) = (w.allocated_width(), w.allocated_height());
            let x = geom.x() + (geom.width() - ww) / 2;
            let y = geom.y() + (geom.height() - wh) / 2;
            w.move_(x.max(0), y.max(0));
        });

        // Map the (unmanaged, focus-proof) overlay first so it can never
        // take the input focus away from the dialog that follows.
        if std::env::var("WINE_UAC_NO_OVERLAY").is_err() {
            overlay.show_all();
            overlay.set_keep_below(true);
        }

        win.show_all();
        win.set_keep_above(true);
        win.set_sensitive(true);
        win.set_accept_focus(true);
        win.present();
        // Ask the window manager / compositor to activate the dialog
        // explicitly: on compositors that ignore _NET_WM_STATE_ABOVE this is
        // what actually moves the X focus onto the right window.
        //
        // Focus must be grabbed AFTER the window is realised.  Calling
        // grab_focus() earlier makes GTK throw it away, leaving no widget with
        // the focus, so keystrokes stop at the window and the Entry stays
        // empty - which is exactly what happened.
        vbox.set_focus_child(Some(&entry));
        entry.grab_focus();

        let win_clone = win.clone();
        let overlay_clone = overlay.clone();
        let tx_yes = tx.clone();
        let tx_no = tx.clone();
        let tx_destroy = tx.clone();

        let entry_for_yes = entry.clone();
        yes.connect_clicked(move |_| {
            if kind.needs_password() {
                let pw = entry_for_yes.text().to_string();
                if !check_sudo_password(&pw) {
                    entry_for_yes.set_text("");
                    entry_for_yes.set_placeholder_text(Some("Wrong password, try again"));
                    return;
                }
                /* Remember it: main() exports this on an inherited fd so the
                 * sudo re-exec inside Wine does not need a terminal. */
                APPROVED_PASSWORD.with(|p| *p.borrow_mut() = Some(pw.clone()));
                /* Also write it straight into the descriptor Wine gave us, so
                 * it is available the moment we return. */
                write_password_out(&pw);
            }
            let _ = tx_yes.send(Decision::Allow);
            win_clone.close();
            overlay_clone.close();
            /* Closing the windows is not enough: gtk::main() keeps running
             * while any GLib main loop level is still referenced.  Quit it
             * explicitly, otherwise the process never reaches rx.recv(). */
            gtk::main_quit();
        });

        let overlay_no = overlay.clone();
        no.connect_clicked(move |_| {
            let _ = tx_no.send(Decision::Deny);
            overlay_no.close();
            gtk::main_quit();
        });

        win.connect_destroy(move |_| {
            let _ = tx_destroy.send(Decision::Deny);
        });
    }

    gtk::main();
    Some(rx.recv().unwrap_or(Decision::Deny))
}

/// Validate a sudo password non-interactively: feed it to `sudo -S -v`.
/// `sudo -v` just updates the timestamp / validates credentials.
fn check_sudo_password(pw: &str) -> bool {
    use std::process::{Stdio, Command};
    let child = Command::new("sudo")
        .args(["-S", "-v"])
        .stdin(Stdio::piped())
        .stdout(Stdio::null())
        .stderr(Stdio::piped())        /* DEBUG: capture sudo's complaint */
        .spawn();
    let mut child = match child {
        Ok(c) => c,
        Err(_) => return false,
    };
    if let Some(mut stdin) = child.stdin.take() {
        let _ = stdin.write_all(pw.as_bytes());
        let _ = stdin.write_all(b"\n");
        // Explicitly close the pipe so sudo sees EOF and stops reading.
        drop(stdin);
    }
    use std::io::Read;
    let mut errbuf = String::new();
    /* Read stderr only AFTER the child exited.  Doing it before wait() makes
     * read_to_string() block forever on an EOF that never arrives while sudo
     * is still running, which deadlocks the whole Yes handler. */
    let status = child.wait();
    if let Some(mut err) = child.stderr.take() {
        let _ = err.read_to_string(&mut errbuf);
    }
    match status {
        Ok(s) if s.success() => true,
        Ok(_) => {
            eprintln!("wineuac: sudo rejected the password: {}", errbuf.trim());
            false
        }
        Err(e) => {
            eprintln!("wineuac: sudo failed to run: {}", e);
            false
        }
    }
}

fn zenity_prompt(program: &str, exe: &str, kind: PromptKind) -> Decision {
    let text = kind.explain(program, exe);
    let mut cmd = Command::new("zenity");
    cmd.arg("--question")
        .arg("--title")
        .arg("User Account Control")
        .arg("--text")
        .arg(&text)
        .arg("--ok-label")
        .arg("Yes")
        .arg("--cancel-label")
        .arg("No");
    if kind.needs_password() {
        cmd.arg("--entry")
            .arg("--hide-text")
            .arg("--entry-text")
            .arg("");
    }
    match cmd.status() {
        Ok(s) if s.success() => {
            if kind.needs_password() {
                if let Ok(out) = Command::new("zenity")
                    .arg("--question").arg("--title").arg("User Account Control")
                    .arg("--text").arg(&text).arg("--ok-label").arg("Yes")
                    .arg("--cancel-label").arg("No").arg("--entry")
                    .arg("--hide-text").arg("--entry-text").arg("")
                    .output()
                {
                    let pw = String::from_utf8_lossy(&out.stdout).trim().to_string();
                    if check_sudo_password(&pw) {
                        Decision::Allow
                    } else {
                        Decision::Deny
                    }
                } else {
                    Decision::Deny
                }
            } else {
                Decision::Allow
            }
        }
        _ => Decision::Deny,
    }
}

fn html_escape(s: &str) -> String {
    s.replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
}
