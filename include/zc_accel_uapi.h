#ifndef ZC_ACCEL_UAPI_H
#define ZC_ACCEL_UAPI_H

#ifdef __KERNEL__
#include <linux/ioctl.h>
#include <linux/types.h>
#else
#include <stdint.h>
#include <sys/ioctl.h>
#endif

#define ZC_ACCEL_DEVICE_NAME   "zc_accel0"
#define ZC_ACCEL_CLASS_NAME    "zc_accel"
#define ZC_ACCEL_SHM_PAGES     16
#define ZC_ACCEL_SHM_SIZE      (ZC_ACCEL_SHM_PAGES * 4096)
#define ZC_ACCEL_RING_CAPACITY 256

struct zc_cmd_desc {
    uint32_t opcode;
    uint32_t flags;
    uint32_t src_offset;
    uint32_t dst_offset;
    uint32_t length;
    uint32_t status;
    uint64_t timestamp_ns;
    uint8_t  reserved[32];
} __attribute__((packed, aligned(64)));

struct zc_shm_header {
    uint32_t magic;
    uint32_t version;
    uint32_t ring_capacity;
    uint32_t doorbell_count;
    volatile uint32_t head;
    volatile uint32_t tail;
    uint8_t  reserved[40];
} __attribute__((packed, aligned(64)));

#define ZC_IOC_MAGIC         'Z'
#define ZC_IOC_RING_DOORBELL _IO(ZC_IOC_MAGIC, 1)
#define ZC_IOC_GET_STATS     _IOR(ZC_IOC_MAGIC, 2, uint64_t)
#define ZC_IOC_RESET_RING    _IO(ZC_IOC_MAGIC, 3)

#endif /* ZC_ACCEL_UAPI_H */
