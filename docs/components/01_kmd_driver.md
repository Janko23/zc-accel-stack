# Component Spec 01: Linux Kernel Mode Driver (`kmd/zc_accel_kmd.c`)

## 1. Component Role
`zc_accel_kmd.ko` is the Ring-0 (`EL1`) kernel driver that bridges physical DRAM and hardware control paths to User Space (`Ring 3` / `EL0`) via `/dev/zc_accel0`.

---

## 2. UML Component & VFS Binding Diagram

```mermaid
classDiagram
    class LinuxVFS {
        +sys_open()
        +sys_mmap()
        +sys_ioctl()
        +sys_close()
    }

    class file_operations {
        +owner = THIS_MODULE
        +open = zc_open
        +release = zc_release
        +mmap = zc_mmap
        +unlocked_ioctl = zc_ioctl
    }

    class ZcAccelKmd {
        -dev_t dev_num
        -cdev zc_cdev
        -class* zc_class
        -device* zc_device
        -void* shm_virt_addr
        -unsigned long shm_order
        -atomic64_t doorbell_hits
        +int zc_accel_init()
        +void zc_accel_exit()
        -int zc_open(inode*, file*)
        -int zc_release(inode*, file*)
        -int zc_mmap(file*, vm_area_struct*)
        -long zc_ioctl(file*, uint, ulong)
    }

    LinuxVFS --> file_operations : dispatches syscalls via f_op
    file_operations --> ZcAccelKmd : invokes static callbacks
```

---

## 3. Module Lifecycle (`__init` & `__exit`)

```mermaid
stateDiagram-v2
    [*] --> Unloaded
    Unloaded --> AllocPages : insmod -> zc_accel_init()
    AllocPages --> RegisterChrdev : __get_free_pages(16 pages) + SetPageReserved()
    RegisterChrdev --> CreateDevNode : alloc_chrdev_region() + cdev_add()
    CreateDevNode --> Active : class_create() + device_create(/dev/zc_accel0)
    Active --> Active : User calls open / mmap / ioctl
    Active --> Cleanup : rmmod -> zc_accel_exit()
    Cleanup --> Unloaded : device_destroy -> cdev_del -> ClearPageReserved -> free_pages
```

---

## 4. Function-by-Function Contract (`kmd/zc_accel_kmd.c`)

| Function | Execution Context | Responsibility | Key Kernel APIs Used |
| :--- | :--- | :--- | :--- |
| `zc_accel_init()` | Process (`insmod`) | Allocates 64 KB contiguous physical RAM, pins pages, registers `/dev/zc_accel0`. | `__get_free_pages()`, `SetPageReserved()`, `alloc_chrdev_region()`, `cdev_add()`, `device_create()` |
| `zc_open()` | Syscall (`open`) | Logs opening PID and validates device access. | `current->pid`, `pr_info()` |
| `zc_mmap()` | Syscall (`mmap`) | Translates kernel virtual address to physical Page Frame Number (`PFN`) and maps into User VMA. | `virt_to_phys()`, `PAGE_SHIFT`, `remap_pfn_range()` |
| `zc_ioctl()` | Syscall (`ioctl`) | Handles doorbell rings (`ZC_IOC_RING_DOORBELL`), stats export, and ring reset. | `atomic64_inc()`, `smp_mb()`, `copy_to_user()` |
| `zc_release()` | Syscall (`close`) | Logs process detachment when file descriptor closes. | `current->pid` |
| `zc_accel_exit()` | Process (`rmmod`) | Tears down `/dev/zc_accel0`, unpins pages, and frees physical memory in reverse order. | `device_destroy()`, `cdev_del()`, `ClearPageReserved()`, `free_pages()` |
