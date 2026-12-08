/*
 * winediskd — external Linux storage service for the merged-root Wine build.
 *
 * Owns the real block-device file descriptors (/dev/sdX etc.) and serves
 * them over a Unix domain socket to the Wine ntdll layer, which presents
 * them as Windows drive objects (\\.\PhysicalDriveN, \\.\HarddiskVolumeN).
 *
 * The Wine side never opens /dev itself; every read/write/ioctl is forwarded
 * here, translated to Windows-shaped structs, and sent back. This mirrors the
 * Windows storage stack (disk.sys -> miniport driver -> port driver) entirely
 * in user space, so partition tools (DiskGenius, etc.) reach raw disks.
 *
 * Security note: raw disk access is inherently dangerous. The user explicitly
 * opted into it for fidelity. We still refuse to open a device the caller has
 * no permission for (open() fails -> WD_ST_PERM), but otherwise we do not gate.
 */

#include "proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <stdint.h>

/* ---------------------------------------------------------------- helpers */

static void put_u32(uint8_t *p, uint32_t v){ p[0]=v; p[1]=v>>8; p[2]=v>>16; p[3]=v>>24; }
static void put_u64(uint8_t *p, uint64_t v){ put_u32(p,(uint32_t)v); put_u32(p+4,(uint32_t)(v>>32)); }
static uint32_t get_u32(const uint8_t *p){ return p[0]|(p[1]<<8)|(p[2]<<16)|((uint32_t)p[3]<<24); }
static uint64_t get_u64(const uint8_t *p){ return (uint64_t)get_u32(p)|((uint64_t)get_u32(p+4)<<32); }

/* device table discovered at startup (re-scanned per ENUM/PING) */
#define MAX_DEV 256
struct devinfo {
    char path[64];
    char model[64];
    uint64_t size;
    int is_volume;
};
static struct devinfo devs[MAX_DEV];
static int ndevs = 0;

static int is_block_name(const char *n)
{
    if (n[0]=='s'&&n[1]=='d'&&n[2]>='a'&&n[2]<='z'&&!n[3]) return 1;
    if (n[0]=='h'&&n[1]=='d'&&n[2]>='a'&&n[2]<='z'&&!n[3]) return 1;
    if (n[0]=='v'&&n[1]=='d'&&n[2]>='a'&&n[2]<='z'&&!n[3]) return 1;
    if (!strncmp(n,"nvme",4)){ const char*p=n+4; while(*p>='0'&&*p<='9')p++;
        if(*p=='n'){p++;while(*p>='0'&&*p<='9')p++; if(!*p||*p=='p') return 1;} }
    if ((n[0]=='s'||n[0]=='h'||n[0]=='v')&&n[1]&&n[2]>='a'&&n[2]<='z'){
        const char*p=n+3; if(*p>='0'&&*p<='9'){while(*p>='0'&&*p<='9')p++; if(!*p) return 1;} }
    /* loopN (whole) and loopNpM (partition) */
    if (!strncmp(n,"loop",4)){ const char*p=n+4; if(*p>='0'&&*p<='9'){
        while(*p>='0'&&*p<='9')p++; if(!*p||*p=='p'){ if(*p=='p'){p++;
        if(*p>='0'&&*p<='9'){while(*p>='0'&&*p<='9')p++; if(!*p) return 1;}} else return 1; } } }
    return 0;
}

static int is_partition(const char *n)
{
    if (!strncmp(n,"nvme",4)){ const char*p=n+4; while(*p>='0'&&*p<='9')p++; return *p=='p'; }
    if ((n[0]=='s'||n[0]=='h'||n[0]=='v')&&n[1]&&n[2]>='a'&&n[2]<='z'){
        const char*p=n+3; return *p>='0'&&*p<='9'; }
    if (!strncmp(n,"loop",4)){ const char*p=n+4; if(*p>='0'&&*p<='9'){
        while(*p>='0'&&*p<='9')p++; return *p=='p'; } }
    return 0;
}

static uint64_t blk_size64(int fd)
{
    uint64_t sz = 0;
    if (ioctl(fd, BLKGETSIZE64, &sz) == 0 && sz > 0) return sz;
    /* Fallback for devices where BLKGETSIZE64 is unavailable/unreliable
     * (loop devices, some virtual disks): ask the kernel the end offset. */
    off_t end = lseek(fd, 0, SEEK_END);
    if (end > 0) return (uint64_t)end;
    return 0;
}

static uint64_t dev_size(const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    uint64_t sz = blk_size64(fd);
    close(fd);
    return sz;
}

static void read_model(const char *dev, char *out, size_t outsz)
{
    out[0]=0;
    /* /dev/sda -> /sys/block/sda/device/model */
    char sys[128];
    const char *base = dev;
    if (!strncmp(base,"/dev/",5)) base += 5;
    snprintf(sys,sizeof(sys),"/sys/block/%s/device/model",base);
    FILE *f = fopen(sys,"r");
    if (f){ if (fgets(out,outsz,f)){ size_t l=strlen(out); while(l&&(out[l-1]=='\n'||out[l-1]=='\r'))out[--l]=0; } fclose(f); }
    if (!out[0]) snprintf(out,outsz,"%s",base);
}

static void rescan_devices(void)
{
    ndevs = 0;
    DIR *d = opendir("/dev");
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) && ndevs < MAX_DEV)
    {
        char path[64];
        struct stat st;
        snprintf(path,sizeof(path),"/dev/%s",de->d_name);
        if (stat(path,&st)!=0 || !S_ISBLK(st.st_mode)) continue;
        if (!is_block_name(de->d_name)) continue;
        /* Skip devices with no usable size (e.g. loop devices without a
         * backing file). Exposing them just confuses Windows disk tools. */
        uint64_t sz = dev_size(path);
        if (!sz) continue;
        struct devinfo *dv = &devs[ndevs];
        snprintf(dv->path,sizeof(dv->path),"%s",path);
        dv->is_volume = is_partition(de->d_name) ? 1 : 0;
        dv->size = sz;
        read_model(de->d_name, dv->model, sizeof(dv->model));
        ndevs++;
    }
    closedir(d);
    /* Stable ordering so PhysicalDriveN / HarddiskVolumeN indices are
     * predictable: whole disks first (by path), then partitions (by path). */
    for (int i=0;i<ndevs-1;i++)
        for (int j=i+1;j<ndevs;j++)
            if (strcmp(devs[i].path, devs[j].path) > 0)
            { struct devinfo t=devs[i]; devs[i]=devs[j]; devs[j]=t; }
}

/* map a windows index (PhysicalDriveN / HarddiskVolumeN) to a device.
 * index space is split: whole disks first (PhysicalDriveN), then volumes. */
static struct devinfo *dev_by_index(uint32_t idx, int is_volume)
{
    int seen = 0;
    for (int i=0;i<ndevs;i++)
    {
        if (devs[i].is_volume != is_volume) continue;
        if (seen == (int)idx) return &devs[i];
        seen++;
    }
    return NULL;
}

/* ---------------------------------------------------------------- sockets */

static int listen_fd = -1;
static int open_fds[MAX_DEV]; /* handle table: handle -> fd (-1 free) */

static void send_msg(int fd, uint16_t type, uint16_t status, const uint8_t *payload, uint32_t len)
{
    uint8_t hdr[WD_HDR_SIZE];
    put_u32(hdr, WINEDISKD_MAGIC);
    hdr[4]=type; hdr[5]=type>>8;
    hdr[6]=status; hdr[7]=status>>8;
    hdr[8]=len; hdr[9]=len>>8; hdr[10]=len>>16; hdr[11]=len>>24;
    send(fd, hdr, WD_HDR_SIZE, 0);
    if (len && payload) send(fd, payload, len, 0);
}

static int recv_exact(int fd, uint8_t *buf, uint32_t len)
{
    uint32_t got = 0;
    while (got < len)
    {
        ssize_t n = recv(fd, buf+got, len-got, 0);
        if (n <= 0) return -1;
        got += n;
    }
    return 0;
}

static int alloc_handle(void)
{
    for (int i=1;i<MAX_DEV;i++) if (open_fds[i]==-1) return i;
    return -1;
}

/* IOCTL translation: Linux -> Windows-shaped output buffer.
 * Returns payload bytes written into out[], or negative for status. */
static int do_ioctl(int fd, uint32_t code, const uint8_t *in, uint32_t inlen,
                    uint8_t *out, uint32_t outcap)
{
    uint32_t dev = (code>>16);
    (void)in; (void)inlen; (void)dev;

    switch (code)
    {
    case 0x70000: /* IOCTL_DISK_GET_DRIVE_GEOMETRY */
    {
        uint64_t sz = 0;
        sz = blk_size64(fd);
        uint32_t bps = 512;
        int spt = 63, tpc = 255;
        uint64_t total_sectors = sz / bps;
        uint64_t cyl = total_sectors / (spt * tpc);
        if (cyl == 0) cyl = 1;
        struct wd_disk_geometry g;
        memset(&g,0,sizeof(g));
        g.cylinders = cyl;
        g.media_type = 0xF8; /* FixedMedia */
        g.tracks_per_cyl = tpc;
        g.sectors_per_track = spt;
        g.bytes_per_sector = bps;
        if (outcap < sizeof(g)) return -WD_ST_NOMEM;
        memcpy(out,&g,sizeof(g));
        return sizeof(g);
    }
    case 0x7405c: /* IOCTL_DISK_GET_LENGTH_INFO */
    {
        uint64_t sz = 0;
        sz = blk_size64(fd);
        struct wd_length_info li;
        li.length = sz;
        if (outcap < sizeof(li)) return -WD_ST_NOMEM;
        memcpy(out,&li,sizeof(li));
        return sizeof(li);
    }
    case 0x2d1080: /* IOCTL_STORAGE_QUERY_PROPERTY (PropertyStandardQuery) */
    {
        uint64_t sz = 0;
        sz = blk_size64(fd);
        const char *vendor = "LINUX";
        const char *product = "WINE-DISK";
        char serial[64]; snprintf(serial,sizeof(serial),"%llu",(unsigned long long)sz);
        uint32_t vlen=strlen(vendor)+1, plen=strlen(product)+1, slen=strlen(serial)+1;
        uint32_t base = sizeof(struct wd_storage_descriptor);
        uint32_t total = base + vlen + plen + slen;
        if (outcap < total) return -WD_ST_NOMEM;
        struct wd_storage_descriptor d;
        memset(&d,0,sizeof(d));
        d.version = 1; d.size = total; d.device_type = 0; d.removable_media = 0;
        d.command_queueing = 1;
        d.vendor_offset = base; d.product_offset = base+vlen; d.serial_offset = base+vlen+plen;
        memcpy(out,&d,sizeof(d));
        memcpy(out+base, vendor, vlen);
        memcpy(out+base+vlen, product, plen);
        memcpy(out+base+vlen+plen, serial, slen);
        return total;
    }
    default:
        return -WD_ST_UNSUPP;
    }
}

static void handle_client(int cfd)
{
    uint8_t hdr[WD_HDR_SIZE];
    for (;;)
    {
        if (recv_exact(cfd, hdr, WD_HDR_SIZE) != 0) break;
        uint32_t magic = get_u32(hdr);
        uint16_t type = hdr[4]|(hdr[5]<<8);
        uint32_t len  = get_u32(hdr+8);
        if (magic != WINEDISKD_MAGIC) break;

        uint8_t *payload = NULL;
        if (len) { payload = malloc(len); if (!payload) break; if (recv_exact(cfd,payload,len)!=0){free(payload);break;} }

        uint8_t out[4096];
        uint32_t outlen = 0;
        uint16_t status = WD_ST_OK;

        switch (type)
        {
        case WD_MSG_PING:
            break;
        case WD_MSG_ENUM:
        {
            rescan_devices();
            uint32_t cnt = ndevs;
            uint32_t off = 4;
            memcpy(out,&cnt,4);
            for (int i=0;i<ndevs;i++)
            {
                struct wd_enum_entry e;
                memset(&e,0,sizeof(e));
                e.index = i; e.is_volume = devs[i].is_volume;
                e.size = devs[i].size;
                snprintf(e.devpath,sizeof(e.devpath),"%s",devs[i].path);
                snprintf(e.model,sizeof(e.model),"%s",devs[i].model);
                memcpy(out+off,&e,sizeof(e)); off += sizeof(e);
            }
            outlen = off;
            break;
        }
        case WD_MSG_OPEN:
        {
            uint32_t idx = payload ? get_u32(payload) : 0;
            int is_vol = (payload && len>=8) ? (int)payload[4] : 0;
            rescan_devices();   /* keep index mapping in sync with ENUM */
            struct devinfo *dv = dev_by_index(idx, is_vol);
            if (!dv) { status = WD_ST_NOENT; break; }
            int h = alloc_handle();
            if (h<0) { status = WD_ST_NOMEM; break; }
            int fd = open(dv->path, O_RDWR);
            if (fd < 0) { status = (errno==EACCES)?WD_ST_PERM:WD_ST_IOERR; break; }
            open_fds[h] = fd;
            put_u32(out, h);
            outlen = 4;
            break;
        }
        case WD_MSG_CLOSE:
        {
            uint32_t h = get_u32(payload);
            if (h<1||h>=MAX_DEV||open_fds[h]==-1) { status=WD_ST_INVAL; break; }
            close(open_fds[h]); open_fds[h]=-1;
            break;
        }
        case WD_MSG_READ:
        {
            uint32_t h = get_u32(payload);
            uint64_t off = get_u64(payload+4);
            uint32_t rl = get_u32(payload+12);
            if (h<1||h>=MAX_DEV||open_fds[h]==-1) { status=WD_ST_INVAL; break; }
            if (rl > sizeof(out)) rl = sizeof(out);
            ssize_t n = pread(open_fds[h], out, rl, off);
            if (n < 0) { status = WD_ST_IOERR; break; }
            outlen = (uint32_t)n;
            break;
        }
        case WD_MSG_WRITE:
        {
            uint32_t h = get_u32(payload);
            uint64_t off = get_u64(payload+4);
            uint32_t wl = len - 12;
            if (h<1||h>=MAX_DEV||open_fds[h]==-1) { status=WD_ST_INVAL; break; }
            ssize_t n = pwrite(open_fds[h], payload+12, wl, off);
            if (n < 0) { status = WD_ST_IOERR; break; }
            put_u32(out, (uint32_t)n); outlen = 4;
            break;
        }
        case WD_MSG_IOCTL:
        {
            uint32_t h = get_u32(payload);
            uint32_t code = get_u32(payload+4);
            const uint8_t *in = payload+8;
            uint32_t inlen = (len>=8) ? len-8 : 0;
            if (h<1||h>=MAX_DEV||open_fds[h]==-1) { status=WD_ST_INVAL; break; }
            int r = do_ioctl(open_fds[h], code, in, inlen, out, sizeof(out));
            if (r < 0) { status = (uint16_t)(-r); outlen = 0; }
            else outlen = (uint32_t)r;
            break;
        }
        default:
            status = WD_ST_INVAL;
        }

        send_msg(cfd, type, status, (outlen?out:NULL), outlen);
        free(payload);
    }
}

int main(void)
{
    for (int i=0;i<MAX_DEV;i++) open_fds[i]=-1;

    unlink(WINEDISKD_SOCK_PATH);
    listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (listen_fd < 0) { perror("socket"); return 1; }
    struct sockaddr_un addr;
    memset(&addr,0,sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path,sizeof(addr.sun_path),"%s",WINEDISKD_SOCK_PATH);
    if (bind(listen_fd,(struct sockaddr*)&addr,sizeof(addr))<0){perror("bind");return 1;}
    if (listen(listen_fd,8)<0){perror("listen");return 1;}
    chmod(WINEDISKD_SOCK_PATH, 0666);
    rescan_devices();
    fprintf(stderr,"winediskd: serving %d block devices on %s\n", ndevs, WINEDISKD_SOCK_PATH);

    for (;;)
    {
        int c = accept(listen_fd,NULL,NULL);
        if (c < 0) continue;
        handle_client(c);
        close(c);
    }
    return 0;
}
