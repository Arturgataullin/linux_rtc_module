#include <linux/module.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/uaccess.h>
#include <linux/rtc.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/time64.h>

#define VIRTUAL_RTC_COUNT 4
#define VIRTUAL_RTC_CDEV_NAME "virtual_rtc"
#define VIRTUAL_RTC_CLASS_NAME "virtual_rtc_class"
#define VIRTUAL_RTC_NAME "virtual_rtc"


struct virtual_rtc {
    struct rtc_time current_time;
    struct mutex lock;
    struct cdev cdev;
    int id;
};

/*static long virtual_rtc_ioctl(struct file* filp, unsigned int cmd, unsigned long arg) {
    struct virtual_rtc* dev = filp->private_data;

    switch (cmd) {
        case RTC_RD_TIME: 
            void __user* user = (void __user*) arg;
            
            mutex_lock(&dev->lock);

            if (copy_to_user(user, &dev->current_time, sizeof(struct rtc_time))) {
                mutex_unlock(&dev->lock);
                return -EFAULT;
            }

            mutex_unlock(&dev->lock);
            break;
        case RTC_SET_TIME:
            void __user* userspace = (void __user*) arg;

            mutex_lock(&dev->lock);
            
            if (copy_from_user(&dev->current_time, userspace, sizeof(struct rtc_time))) {
                mutex_unlock(&dev->lock);
                return -EFAULT;
            }


            mutex_unlock(&dev->lock);
            break;
        default:
                return -ENOTTY;
    }
    return 0;
}
*/
static ssize_t virtual_rtc_read(struct file* filp, char __user* buf, size_t count, loff_t *f_pos) {
    struct virtual_rtc* dev = filp->private_data;

    ssize_t retval;

    mutex_lock(&dev->lock);
    if (copy_to_user(buf, &dev->current_time, sizeof(struct rtc_time))) {
        mutex_unlock(&dev->lock);
        retval = -EFAULT;
    }
    else {
        retval = sizeof(struct rtc_time);
        *f_pos += retval;
    }

    mutex_unlock(&dev->lock);
    return retval;
}

static ssize_t virtual_rtc_write(struct file* filp, const char __user* buf, size_t count, loff_t* f_pos) {
    struct virtual_rtc* dev = filp->private_data;
    
    ssize_t retval;
    mutex_lock(&dev->lock);
    if (copy_from_user(&dev->current_time, buf, sizeof(struct rtc_time))) {    
        mutex_unlock(&dev->lock);
        retval = -EFAULT;
    }
    else {
        retval = sizeof(struct rtc_time);
        f_pos += retval;
    }
    mutex_unlock(&dev->lock);
    return retval;
}

static int virtual_rtc_open(struct inode* inode, struct file* filp) {
    struct virtual_rtc* dev;
    
    dev = container_of(inode->i_cdev, struct virtual_rtc, cdev);
    
    filp->private_data = dev;

    try_module_get(THIS_MODULE);

    pr_info("virtual rtc module number %d loaded\n", dev->id);
    return 0;
}
    
static int virtual_rtc_release(struct inode* inode, struct file* filp) {

    struct virtual_rtc* dev = filp->private_data;

    module_put(THIS_MODULE);
    
    pr_info("virtual rtc module number %d unloaded\n", dev->id);
    return 0;
}

static const struct file_operations virtual_rtc_fops = {
    .owner = THIS_MODULE, 
    .open = virtual_rtc_open,
    .release = virtual_rtc_release,
    .read = virtual_rtc_read,
    .write = virtual_rtc_write,
  //  .unlocked_ioctl = virtual_rtc_ioctl,
}; 

static int virtual_rtc_major = 0;
static int virtual_rtc_minor = 0;
static struct class* virtual_rtc_class = NULL;
static struct virtual_rtc* virtual_rtc_devices[VIRTUAL_RTC_COUNT]; 

static int virtual_rtc_setup_cdev(struct virtual_rtc *dev, int index)
{
    int err;
    dev_t devno;
    struct device* rtc_dev;
    devno = MKDEV(virtual_rtc_major, virtual_rtc_minor + index);
    
    cdev_init(&dev->cdev, &virtual_rtc_fops);
    dev->cdev.owner = THIS_MODULE;
    
    err = cdev_add(&dev->cdev, devno, 1);
    if (err) {
        pr_err("failed to add cdev %d\n", index);
        return err;
    }
    
    rtc_dev = device_create(virtual_rtc_class, NULL, devno, NULL, "rtc%d", index);
    if (IS_ERR(rtc_dev)) {
        err = PTR_ERR(rtc_dev);
        cdev_del(&dev->cdev);
        pr_err("failed to create device %d\n", index);
        return err;
    }
    
    dev->id = index;
    return 0;
}    

static void virtual_rtc_set_default_time(struct virtual_rtc *dev)
{
    struct timespec64 ts;
    struct rtc_time tm;
    
    ktime_get_real_ts64(&ts);
    
    rtc_time64_to_tm(ts.tv_sec, &tm);
    
    mutex_lock(&dev->lock);
    dev->current_time = tm;
    mutex_unlock(&dev->lock);
    
    pr_info("set default time for device %d\n", dev->id);
}

static int __init virtual_rtc_init(void ) {
    int i, err;
    dev_t devno;

    if (virtual_rtc_major) {
        devno = MKDEV(virtual_rtc_major, virtual_rtc_minor);
        err = register_chrdev_region(devno, VIRTUAL_RTC_COUNT, VIRTUAL_RTC_NAME);
    }
    else {
        err = alloc_chrdev_region(&devno, virtual_rtc_minor, VIRTUAL_RTC_COUNT, VIRTUAL_RTC_NAME);
        virtual_rtc_major = MAJOR(devno);
    }
    if (err < 0) {
        pr_info("failed to alloc chrdev region\n");
        return err;
    }
      

    if (!virtual_rtc_class) {
        virtual_rtc_class = class_create(VIRTUAL_RTC_CLASS_NAME);
        if (IS_ERR(virtual_rtc_class)) {
            err = PTR_ERR(virtual_rtc_class);
            pr_err("failed to create virtual rtc class\n");
            goto fail_class;
        }
    }

    for (i = 0; i < VIRTUAL_RTC_COUNT; i++) {
       virtual_rtc_devices[i] = kzalloc(sizeof(struct virtual_rtc), GFP_KERNEL);
        if (!virtual_rtc_devices[i]) {
            err = -ENOMEM;
            pr_err("failed to alloc device number %d\n", i);
            goto fail_devices;
        }
        mutex_init(&virtual_rtc_devices[i]->lock);
        virtual_rtc_set_default_time(virtual_rtc_devices[i]);
        err = virtual_rtc_setup_cdev(virtual_rtc_devices[i], i);
        if (err) {
            pr_err("failed to setup cdev %d\n", i);
            kfree(virtual_rtc_devices[i]);
            virtual_rtc_devices[i] = NULL;
            goto fail_devices;
        }
        pr_info("virtual rtc dev %d successully created\n", i);
    }
    
    pr_info("virtual rtc module initialized successfully\n");

    return 0;

fail_devices:
        while (--i >= 0) {
            if (virtual_rtc_devices[i]) {
                dev_t devno = MKDEV(virtual_rtc_major, virtual_rtc_minor + i);
                device_destroy(virtual_rtc_class, devno);
                cdev_del(&virtual_rtc_devices[i]->cdev);
                kfree(virtual_rtc_devices[i]);
            }
        }
        if (virtual_rtc_class) {
            class_destroy(virtual_rtc_class);
            virtual_rtc_class = NULL;
        }

fail_class:
        unregister_chrdev_region(MKDEV(virtual_rtc_major, virtual_rtc_minor), VIRTUAL_RTC_COUNT);
        return err;
}

static void __exit virtual_rtc_exit(void ) {
    int i;
    
    for (i = 0; i < VIRTUAL_RTC_COUNT; i++) {
        if (virtual_rtc_devices[i]) {
            dev_t devno = MKDEV(virtual_rtc_major, virtual_rtc_minor + i);
            device_destroy(virtual_rtc_class, devno);
            cdev_del(&virtual_rtc_devices[i]->cdev);
            kfree(virtual_rtc_devices[i]);
            virtual_rtc_devices[i] = NULL;
            pr_info("virtual rtc dev %d destroyed\n", i);
        }
    }
    if (virtual_rtc_class) {
        class_destroy(virtual_rtc_class);
        virtual_rtc_class = NULL;
    }
    unregister_chrdev_region(MKDEV(virtual_rtc_major, virtual_rtc_minor), VIRTUAL_RTC_COUNT);
    virtual_rtc_major = 0;
    pr_info("virtual rtc module exited successfully\n");
}

module_init(virtual_rtc_init);
module_exit(virtual_rtc_exit);
MODULE_LICENSE("GPL");

