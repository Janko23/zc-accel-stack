#ifndef ZC_ACCEL_UAPI_H
#define ZC_ACCEL_UAPI_H

/* 1. DUAL-WORLD COMPILER GUARD
#ifdef __KERNEL__
#include <linux/ioctl.h>
#include <linux/types.h>
#else
#include <stdint.h>
#include <sys/ioctl.h>
#endif

/* 2. DEVICE & SHARED MEMORY CONSTANTS */
#define ZC_ACCEL_DEVICE_NAME  "zc_accel0"
#define ZC_ACCEL_CLASS_NAME   "zc_accel"
#define ZC_ACCEL_SHM_PAGES        16
#define ZC_ACCEL_SHM_SIZE     (ZC_ACCEL_SHM_PAGES * 4096) /* 16 * 4096 = 64 KB pinned DMA  buffer */
#define ZC_ACCEL_RING_CAPACITY    256                     /* Power of 2 for bitmask wrap-around */

/* 3. COMMAND DESCRIPTOR (64-BYTE CACHE LINE) */
struct zc_cmd_desc {
  uint32_t opcode;    /* 1 = NOP/PING, 2 = GEMM_TILE, 3 =  MEM_COMPACT */
  uint32_t flags;
  uint32_t src_offset; /* Offset inside mmap'd payload region */
  uint32_t dst_offset;
  uint32_t length;     /* Payload size in bytes */
  uint32_t status;     /* Written by device/worker upon completion */
  uint64_t timestamp_ns;
  uint8_t  reserve[32];  /* Pad to exact 64-byte x86/ARM/RISC-V cache line */
}  __attribute__((packed,  aligned(64)));

/* 4. SHARED RING CONTROL HEADER (64-BYTE CACHE  LINE)  */
struct zc_shm_header {
  uint32_t magic; /* 0x5A434143 ("ZCAC") */
  uint32_t version;
  uint32_t ring_capacity;
  uint32_t doorbel_count;
  volatile uint32_t head; /* Producer index (User Space writes) */
  volatile uint32_t tail; /* Consumer index (Kernel/Device  writes) */
  uint8_t  reserved[40];  /* Pad header to 64-byte cache line */
} __atribute__((packed, aligned(64)));

/* 5. IOCTL COMMAND NUMBERS */
#define ZC_IOC_MAGIC          'Z'
#define ZC_IOC_RING_DOORBELL  _IO(ZC_IOC_MAGIC, 1)
#define ZC_IOC_GET_STATS      _IOR(ZC_IOC_MAGIC, 2, uint64_t)
#define ZC_IOC_RESET_RING     _IO(ZC_IOC_MAGIC, 3)

#endif /* ZC_ACCEL_UAPI_H */
