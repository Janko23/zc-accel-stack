/* CHUNK 1, MCU -> Linux translation*/
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/version.h>
#include <asm/io.h>

#include "../include/zc_accel_uapi.h"

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Janko Tovilovic");
MODULE_DESCRIPTION("Zero-Copy Accelerator Kernel Mode Driver (DMA/mmap + IOCTL Doorbell)");
MODULE_VERSION("0.1.0");

static dev_t dev_num;
static struct cdev zc_cdev;
static struct class *zc_class;
static struct device *zc_device;

static void *shm_virt_addr = NULL;
static unsigned long shm_order = 0;
static atomic64_t doorbell_hits = ATOMIC64_INIT(0);

/* Chunk 2, open, release and Zero-Copy mmap*/
static int zc_open(struct inode *inode, struct file *file)
{
  pr_info("zc_accel: device opened by PID %d\n", current->pid);
  return 0;
}

static int zc_release(struct inode *inode, struct file *file)
{
    pr_info("zc_accel: device closed by PID %d\n", current->pid);
    return 0;
}

static int zc_mmap(struct file *filp, struct vm_area_struct *vma)
{
  unsigned long size = vma->vm_end - vma->vm_start;
  unsigned long pfn = virt_to_phys(shm_virt_addr) >> PAGE_SHFT;
  
  if (size > ZC_ACCEL_SHM_SIZE) {
        pr_err("zc_accel: mmap size %lu exceeds buffer size %d\n", size, ZC_ACCEL_SHM_SIZE);
        return -EINVAL;
  }

  if (remap_pfn_range(vma, vma->vm_start, pfn, size, vma->vm_page_prot)) {
      pr_err("zc_accel: remap_pfn_range failed\n");
      return -EAGAIN;
  }

  pr_info("zc_accel: mapped %lu bytes (PFN 0x%lx) to user VMA 0x%lx\n",
          size, pfn, vma->vm_start);
  return 0;
}

static long zc_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
  struct zc_shm_header *hdr = (struct zc_shm_header *)shm_virt_addr;
  uint64_t stats;
  
  switch (cmd) {
  case ZC_IOC_RING_DOORBELL:
    atomic64_inc(&doorbell_hits);
  }
}

/* Chunk 3, The ioctl Doorbell & file_operations Table*/

static long zc_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
    struct zc_shm_header *hdr = (struct zc_shm_header *)shm_virt_addr;
    uint64_t stats;

    switch (cmd) {
    case ZC_IOC_RING_DOORBELL:
        atomic64_inc(&doorbell_hits);
        hdr->doorbell_count = (uint32_t)atomic64_read(&doorbell_hits);
        smp_mb();
        hdr->tail = hdr->head;
        break;

    case ZC_IOC_GET_STATS:
        stats = (uint64_t)atomic64_read(&doorbell_hits);
        if (copy_to_user((uint64_t __user *)arg, &stats, sizeof(stats)))
            return -EFAULT;
        break;

    case ZC_IOC_RESET_RING:
        hdr->head = 0;
        hdr->tail = 0;
        hdr->doorbell_count = 0;
        atomic64_set(&doorbell_hits, 0);
        break;

    default:
        return -ENOTTY;
    }

    return 0;
}

static const struct file_operations zc_fops = {
    .owner          = THIS_MODULE,
    .open           = zc_open,
    .release        = zc_release,
    .mmap           = zc_mmap,
    .unlocked_ioctl = zc_ioctl,
};

/* Chunk 4, Module Entry (__init) & Exit (__exit) */
static int __init zc_accel_init(void)
{
    int ret;
    struct page *page;
    int i;
    struct zc_shm_header *hdr;

    shm_order = get_order(ZC_ACCEL_SHM_SIZE);
    shm_virt_addr = (void *)__get_free_pages(GFP_KERNEL | __GFP_ZERO, shm_order);
    if (!shm_virt_addr) {
        pr_err("zc_accel: failed to allocate contiguous DMA pages\n");
        return -ENOMEM;
    }

    page = virt_to_page(shm_virt_addr);
    for (i = 0; i < (1 << shm_order); i++)
        SetPageReserved(page + i);

    hdr = (struct zc_shm_header *)shm_virt_addr;
    hdr->magic = 0x5A434143;
    hdr->version = 1;
    hdr->ring_capacity = ZC_ACCEL_RING_CAPACITY;

    ret = alloc_chrdev_region(&dev_num, 0, 1, ZC_ACCEL_DEVICE_NAME);
    if (ret < 0)
        goto err_free_pages;

    cdev_init(&zc_cdev, &zc_fops);
    zc_cdev.owner = THIS_MODULE;
    ret = cdev_add(&zc_cdev, dev_num, 1);
    if (ret < 0)
        goto err_unreg_chrdev;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
    zc_class = class_create(ZC_ACCEL_CLASS_NAME);
#else
    zc_class = class_create(THIS_MODULE, ZC_ACCEL_CLASS_NAME);
#endif
    if (IS_ERR(zc_class)) {
        ret = PTR_ERR(zc_class);
        goto err_cdev_del;
    }

    zc_device = device_create(zc_class, NULL, dev_num, NULL, ZC_ACCEL_DEVICE_NAME);
    if (IS_ERR(zc_device)) {
        ret = PTR_ERR(zc_device);
        goto err_class_destroy;
    }

    pr_info("zc_accel: loaded! /dev/%s (major=%d, minor=%d), phys_addr=0x%llx\n",
            ZC_ACCEL_DEVICE_NAME, MAJOR(dev_num), MINOR(dev_num),
            (unsigned long long)virt_to_phys(shm_virt_addr));
    return 0;

err_class_destroy:
    class_destroy(zc_class);
err_cdev_del:
    cdev_del(&zc_cdev);
err_unreg_chrdev:
    unregister_chrdev_region(dev_num, 1);
err_free_pages:
    free_pages((unsigned long)shm_virt_addr, shm_order);
    return ret;
}

static void __exit zc_accel_exit(void)
{
    struct page *page = virt_to_page(shm_virt_addr);
    int i;

    device_destroy(zc_class, dev_num);
    class_destroy(zc_class);
    cdev_del(&zc_cdev);
    unregister_chrdev_region(dev_num, 1);

    for (i = 0; i < (1 << shm_order); i++)
        ClearPageReserved(page + i);
    free_pages((unsigned long)shm_virt_addr, shm_order);

    pr_info("zc_accel: unloaded cleanly.\n");
}

module_init(zc_accel_init);
module_exit(zc_accel_exit);
