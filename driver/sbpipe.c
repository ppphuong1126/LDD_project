#include <linux/poll.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/uaccess.h>
#include <linux/errno.h>
#include <linux/mutex.h>
#include <linux/wait.h>
#include <linux/slab.h>
#include <linux/moduleparam.h>
#include <linux/string.h>
#define DEVICE_NAME "sbpipe"
#define NUM_DEVICES 2

static unsigned int capacity = 4096;
module_param(capacity, uint, 0444);
MODULE_PARM_DESC(capacity, "ring buffer capacity");

struct sbpipe_device {
    struct cdev cdev;
    dev_t devt;
    char *buffer;
    size_t capacity;
    size_t head;
    size_t count;
    size_t tail;
    struct mutex lock;
    wait_queue_head_t read_queue;
    wait_queue_head_t write_queue;
    unsigned int readers;
    unsigned int writers;
    struct mutex read_lock;
};

static struct sbpipe_device sbdev[NUM_DEVICES];
static struct class *sbclass;

static int simplebuf_open(struct inode *inode, struct file *filp)
{
    struct sbpipe_device *dev;
    int ret;
    dev = container_of(inode->i_cdev, struct sbpipe_device, cdev);
    filp->private_data = dev;
    ret = stream_open(inode, filp);
    if(ret) return ret;
    mutex_lock(&dev->lock);
    if (filp->f_mode & FMODE_READ) dev->readers++;
    if (filp->f_mode & FMODE_WRITE) dev->writers++;
    mutex_unlock(&dev->lock);
    pr_info("simplebuf: opened\n");

    return 0;
}

static int simplebuf_release(struct inode *inode, struct file *filp)
{
    struct sbpipe_device *dev = filp->private_data;
    mutex_lock(&dev->lock);
    if (filp->f_mode & FMODE_READ) dev->readers--;
    if (filp->f_mode & FMODE_WRITE) dev->writers--;
    mutex_unlock(&dev->lock);
    wake_up_interruptible(&dev->read_queue);
    wake_up_interruptible(&dev->write_queue);
    pr_info("sbpipe: released\n");

    return 0;
}

static ssize_t simplebuf_read(struct file *filp, char __user *buf, size_t count, loff_t *ppos)
{
    struct sbpipe_device *dev = filp->private_data;
    char *data;
    size_t copied, first;
    int ret;
    if (count == 0) return 0;

    if (count > dev->capacity) count = dev->capacity;
    if (filp->f_flags & O_NONBLOCK) {
        if (!mutex_trylock(&dev->read_lock)) return -EAGAIN;
    } else {
        ret = mutex_lock_interruptible(&dev->read_lock);
        if (ret) return ret;
    }

    data = kmalloc(count, GFP_KERNEL);
    if (!data) {
        mutex_unlock(&dev->read_lock);
        return -ENOMEM;
    }

    while (1) {
        mutex_lock(&dev->lock);

        if (dev->count > 0) {
            copied = min(count, dev->count);
            first = min(copied, dev->capacity - dev->head);
            memcpy(data, dev->buffer + dev->head, first);
            if (copied > first) memcpy(data + first, dev->buffer, copied - first);
            mutex_unlock(&dev->lock);
            if (copy_to_user(buf, data, copied)) {
                kfree(data);
                mutex_unlock(&dev->read_lock);
                return -EFAULT;
            }
            mutex_lock(&dev->lock);
            dev->head = (dev->head + copied) % dev->capacity;
            dev->count -= copied;
            mutex_unlock(&dev->lock);
            wake_up_interruptible(&dev->write_queue);
            kfree(data);
            mutex_unlock(&dev->read_lock);
            return copied;
        }

        if (dev->writers == 0) {
            mutex_unlock(&dev->lock);
            kfree(data);
            mutex_unlock(&dev->read_lock);
            return 0;
        }

        mutex_unlock(&dev->lock);

        if (filp->f_flags & O_NONBLOCK) {
            kfree(data);
            mutex_unlock(&dev->read_lock);
            return -EAGAIN;
        }

        ret = wait_event_interruptible(
            dev->read_queue,
            READ_ONCE(dev->count) > 0 ||
            READ_ONCE(dev->writers) == 0
        );

        if (ret) {
            kfree(data);
            mutex_unlock(&dev->read_lock);
            return ret;
        }
    }
}

static ssize_t simplebuf_write(struct file *filp, const char __user *buf,
                               size_t count, loff_t *ppos)
{
    struct sbpipe_device *dev = filp->private_data;
    char *data;
    size_t available, copied, first;
    int ret;
    if (count == 0) return 0;
    if(count <=64 && count > dev->capacity) return -EMSGSIZE;
    data = memdup_user(buf, count);
    if(IS_ERR(data)) return PTR_ERR(data);
    while(1){
        mutex_lock(&dev->lock);
        available = dev->capacity - dev->count;
        if(available >= (count <=64 ? count : 1)){
            copied = count;
            if(copied > available) copied = available;
            first = min(copied, dev->capacity - dev->tail);
            memcpy(dev->buffer + dev->tail, data, first);
            if (copied > first) memcpy(dev->buffer, data + first, copied - first);
            dev->tail = (dev->tail + copied) % dev->capacity;
            dev->count += copied;
            mutex_unlock(&dev->lock);
            wake_up_interruptible(&dev->read_queue);
            kfree(data);
            return copied;
        }
        mutex_unlock(&dev->lock);
        if (filp->f_flags & O_NONBLOCK) {
            kfree(data);
            return -EAGAIN;
        }
        ret = wait_event_interruptible(
            dev->write_queue,
            dev->capacity - READ_ONCE(dev->count) >=
            (count <= 64 ? count : 1)
        );
        if (ret) {
            kfree(data);
            return ret;
        }
    }
}
static __poll_t simplebuf_poll(struct file *filp, poll_table *wait)
{
    struct sbpipe_device *dev = filp->private_data;
    __poll_t mask = 0;

    poll_wait(filp, &dev->read_queue, wait);
    poll_wait(filp, &dev->write_queue, wait);

    if (READ_ONCE(dev->count) > 0)
        mask |= EPOLLIN | EPOLLRDNORM;

    if (READ_ONCE(dev->count) < dev->capacity)
        mask |= EPOLLOUT | EPOLLWRNORM;

    return mask;
}
static const struct file_operations simplebuf_fops = {
    .owner   = THIS_MODULE,
    .open    = simplebuf_open,
    .release = simplebuf_release,
    .read    = simplebuf_read,
    .write   = simplebuf_write,
    .llseek = no_llseek,
    .poll = simplebuf_poll,
};

static int __init simplebuf_init(void)
{
    int buffer_count = 0;
    struct device *dev;
    int ret;
    int i;
    int cdev_count = 0;
    int device_count = 0;

    if (capacity == 0)
        return -EINVAL;

    ret = alloc_chrdev_region(&sbdev[0].devt, 0, NUM_DEVICES, DEVICE_NAME);

    if (ret < 0) return ret;

    for(i = 0; i<NUM_DEVICES; ++i){
        mutex_init(&sbdev[i].read_lock);
        sbdev[i].devt = sbdev[0].devt + i;
        sbdev[i].buffer = kzalloc(capacity, GFP_KERNEL);

        if (!sbdev[i].buffer) {
            ret = -ENOMEM;
            goto err_buffer;
        }

        buffer_count++;
        sbdev[i].capacity = capacity;
        sbdev[i].head = 0;
        sbdev[i].tail = 0;
        sbdev[i].count = 0;
        mutex_init(&sbdev[i].lock);
        init_waitqueue_head(&sbdev[i].read_queue);
        init_waitqueue_head(&sbdev[i].write_queue);
        sbdev[i].readers = 0;
        sbdev[i].writers = 0;
    }

    for (i = 0; i < NUM_DEVICES; i++) {
        cdev_init(&sbdev[i].cdev, &simplebuf_fops);
        sbdev[i].cdev.owner = THIS_MODULE;
        ret = cdev_add(&sbdev[i].cdev, sbdev[i].devt, 1);

        if (ret < 0) goto err_cdev;

        cdev_count++;
    }

    sbclass = class_create(THIS_MODULE, DEVICE_NAME);

    if (IS_ERR(sbclass)) {
        ret = PTR_ERR(sbclass);
        goto err_cdev;
    }

    for(i = 0; i < NUM_DEVICES; i++) {
        dev = device_create(sbclass, NULL, sbdev[i].devt, NULL, "sbpipe%d", i);

        if (IS_ERR(dev)) {
            ret = PTR_ERR(dev);
            goto err_devices;
        }

        device_count++;
        pr_info(
        "sbpipe: registered sbpipe%d (major=%u, minor=%u)\n",
        i,
        MAJOR(sbdev[i].devt),
        MINOR(sbdev[i].devt));
    }

    return 0;

err_devices:
    while (device_count > 0) {
        device_count--;
        device_destroy(sbclass, sbdev[device_count].devt);
    }

    class_destroy(sbclass);

err_cdev:
    while (cdev_count > 0) {
        cdev_count--;
        cdev_del(&sbdev[cdev_count].cdev);
    }

err_buffer:
    while (buffer_count > 0) {
        buffer_count--;
        kfree(sbdev[buffer_count].buffer);
        sbdev[buffer_count].buffer = NULL;
    }

    unregister_chrdev_region(sbdev[0].devt, NUM_DEVICES);

    return ret;
}

static void __exit simplebuf_exit(void)
{
    int i;
    for (i = 0; i < NUM_DEVICES; i++) {
        device_destroy(sbclass, sbdev[i].devt);
    }

    class_destroy(sbclass);

    for (i = 0; i < NUM_DEVICES; i++) {
        cdev_del(&sbdev[i].cdev);
    }
    for (i = 0; i < NUM_DEVICES; i++) {
        kfree(sbdev[i].buffer);
        sbdev[i].buffer = NULL;
    }
    unregister_chrdev_region(sbdev[0].devt, NUM_DEVICES);
    pr_info("sbpipe: unregistered\n");
}

module_init(simplebuf_init);
module_exit(simplebuf_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Phuong");