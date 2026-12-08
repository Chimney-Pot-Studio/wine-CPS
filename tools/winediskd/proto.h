/*
 * winediskd protocol definitions.
 *
 * Shared between the winediskd daemon (external Linux service that owns the
 * real block-device fds) and the Wine ntdll layer that acts as the
 * in-Wine "simulated Windows storage service" (disk.sys equivalent).
 *
 * All multi-byte integers are little-endian on the wire. Messages are a
 * fixed header followed by an optional payload.
 *
 * Layout:
 *   [ magic 4B ][ type 2B ][ status 2B ][ length 4B ][ payload length B ]
 *
 * The daemon owns /dev/sdX fds. The Wine side never touches /dev directly;
 * every read/write/ioctl is forwarded over the Unix socket and answered by
 * the daemon, which translates Linux results into Windows-shaped structs.
 */
#ifndef WINEDISKD_PROTO_H
#define WINEDISKD_PROTO_H

#include <stdint.h>

#define WINEDISKD_MAGIC      0x57444b44u   /* "WDKD" */
#define WINEDISKD_SOCK_PATH  "/tmp/.winediskd.sock"

/* message types (client -> daemon / daemon -> client share the same codes;
 * direction is implied by who sends) */
#define WD_MSG_OPEN          0x0001   /* req: dev_index(u4)  rsp: handle(u4) */
#define WD_MSG_CLOSE         0x0002   /* req: handle(u4) */
#define WD_MSG_READ          0x0003   /* req: handle(u4) off(u8) len(u4)  rsp: data */
#define WD_MSG_WRITE         0x0004   /* req: handle(u4) off(u8) data     rsp: written(u4) */
#define WD_MSG_IOCTL         0x0005   /* req: handle(u4) code(u4) in[]  rsp: out[] */
#define WD_MSG_ENUM          0x0006   /* req: none  rsp: count(u4) + entries */
#define WD_MSG_PING          0x0007   /* req: none  rsp: none (status OK) */

/* status codes (in header.status) */
#define WD_ST_OK             0x0000
#define WD_ST_NOENT          0x0001   /* device index not found */
#define WD_ST_PERM           0x0002   /* permission denied on /dev */
#define WD_ST_INVAL          0x0003   /* bad handle / param */
#define WD_ST_IOERR          0x0004
#define WD_ST_UNSUPP         0x0005   /* ioctl not translated yet */
#define WD_ST_NOMEM          0x0006

/* ---- Windows-shaped structs returned inside IOCTL payloads ----
 * These mirror the exact on-wire layouts Wine expects, so the ntdll side
 * can copy them straight into the caller's output buffer. */

/* DISK_GEOMETRY (WINIOCTL.H) */
struct wd_disk_geometry {
    uint64_t cylinders;       /* LARGE_INTEGER */
    uint32_t media_type;      /* MEDIA_TYPE */
    uint32_t tracks_per_cyl;  /* DWORD */
    uint32_t sectors_per_track;
    uint32_t bytes_per_sector;
};

/* GET_LENGTH_INFORMATION */
struct wd_length_info {
    uint64_t length;          /* LARGE_INTEGER */
};

/* STORAGE_DEVICE_DESCRIPTOR (variable). We send a fixed prefix plus the
 * two inline strings (vendor + product + serial) as NUL-terminated blobs
 * appended after the struct; the ntdll side fills the offsets. */
struct wd_storage_descriptor {
    uint32_t version;
    uint32_t size;            /* total including strings */
    uint8_t  device_type;
    uint8_t  removable_media;
    uint8_t  command_queueing;
    uint32_t vendor_offset;
    uint32_t product_offset;
    uint32_t serial_offset;
    /* followed by: vendor\0 product\0 serial\0 */
};

/* DRIVE_LAYOUT_INFORMATION_EX header (we send the GPT/MBR entries after it).
 * PartitionCount is sent first, then this header, then entries. */
struct wd_partition_entry {
    uint8_t  type;            /* 0 = MBR, 1 = GPT */
    uint32_t partition_count;
    uint32_t signature;       /* MBR signature or GPT disk id low bits */
    /* then wd_part_info[partition_count] */
};

struct wd_part_info {
    uint32_t partition_number;
    uint64_t starting_offset; /* bytes */
    uint64_t partition_length; /* bytes */
    uint32_t partition_type;   /* MBR: byte type ; GPT: 0 */
    uint8_t  gpt;             /* 1 if GPT */
    uint8_t  bootable;
    uint8_t  reserved[2];
    /* for GPT we also carry the GUID; omitted in v1, type filled as 0xEE-ish */
};

/* ENUM entry: maps a Windows "disk/volume" index to a Linux device. */
struct wd_enum_entry {
    uint32_t index;           /* PhysicalDriveN / HarddiskVolumeN number */
    uint8_t  is_volume;       /* 0 = whole disk, 1 = partition */
    uint8_t  reserved[3];
    uint64_t size;            /* bytes */
    char     devpath[64];     /* e.g. /dev/sda */
    char     model[64];       /* from /sys/block/<dev>/device/model or "" */
};

#define WD_HDR_SIZE (4 + 2 + 2 + 4)

#endif /* WINEDISKD_PROTO_H */
