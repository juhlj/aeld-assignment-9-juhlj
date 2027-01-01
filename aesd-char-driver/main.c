/**
 * @file aesdchar.c
 * @brief Functions and data related to the AESD char driver implementation
 *
 * Based on the implementation of the "scull" device driver, found in
 * Linux Device Drivers example code.
 *
 * @author Dan Walkes
 * @date 2019-10-22
 * @copyright Copyright (c) 2019
 *
 */

#include <linux/module.h>
#include <linux/init.h>
#include <linux/printk.h>
#include <linux/types.h>
#include <linux/cdev.h>
#include <linux/fs.h> // file_operations
#include <linux/string.h>
#include "aesd-circular-buffer.h"
#include "aesdchar.h"
#include "asm-generic/errno-base.h"
#include "asm-generic/errno.h"
#include "asm/string.h"
#include "asm/uaccess.h"
#include "linux/err.h"
#include "linux/gfp_types.h"
#include "linux/mutex.h"
#include "linux/slab.h"
#include "linux/stddef.h"
#include "linux/uaccess.h"
#include "aesd_ioctl.h"
int aesd_major =   0; // use dynamic major
int aesd_minor =   0;
struct aesd_dev dev_aesd;
MODULE_AUTHOR("juhlj"); /** TODO: fill in your name **/
MODULE_LICENSE("Dual BSD/GPL");



int aesd_open(struct inode *inode, struct file *filp)
{
    PDEBUG("open");
    struct aesd_dev *dev = (struct aesd_dev *)container_of(inode->i_cdev, struct aesd_dev, cdev);
    	if (!dev) {
		return -ENODEV;
	}
    filp->private_data = dev;
    
    return 0;
    
    	
}

int aesd_release(struct inode *inode, struct file *filp)
{
   PDEBUG("release");
    return 0;
}
long int aesd_ioctl(struct file *filp, unsigned int cmd, long unsigned int arg) {
	int i = 0;
	struct aesd_seekto aesd_seek;
	int retval = -ENOTTY;
	struct aesd_dev *dev;
	uint8_t index;
	loff_t off, pos = 0;
	dev = filp->private_data;

	if (!cmd | !arg) {
		return -EINVAL;
	}
	if (mutex_lock_interruptible(&dev->lock) == -EINTR) { 
		return -EINTR;	
	}
	switch(cmd) {
		case AESD_IOC_MAGIC:
			if (copy_from_user(&aesd_seek, (void *)arg, sizeof(struct aesd_seekto))) {
				retval = -EFAULT;
				goto out;
			}
			if (aesd_seek.write_cmd < AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED)  {
					
				for (int i = 0;i < aesd_seek.write_cmd;i++) {
					index = (i + dev->circular_buff.out_offs) % AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED;
					if (dev->circular_buff.entry[index].buffptr) {
						off = dev->circular_buff.entry[index].size;
						pos += dev->circular_buff.entry[index].size;
					} else {
						break;
					}
				}
				if (!aesd_seek.write_cmd) {
					aesd_seek.write_cmd_offset < dev->circular_buff.entry[dev->circular_buff.out_offs].size ? (filp->f_pos = aesd_seek.write_cmd_offset) : (pos = -EINVAL) ;
				} else {
					aesd_seek.write_cmd_offset < off ? (filp->f_pos = pos + aesd_seek.write_cmd_offset) : (pos = -EINVAL) ;
				}
				retval = pos;
				goto out;
			} else {
				retval = -EINVAL;
				goto out;
			}
			break;
		default:
			break;
	}
out:
	mutex_unlock(&dev->lock);
	return retval;
	
}
loff_t aesd_llseek(struct file *filp, loff_t offset, int whence) {
	loff_t size_buf;
	struct aesd_dev *dev;
	loff_t retval;

	dev = filp->private_data;
	if (mutex_lock_interruptible(&dev->lock) == -EINTR) { 
		return -EINTR;
	}
	if (!(size_buf = aesd_circular_buffer_total_size(&dev->circular_buff))) { 
		retval = size_buf;
		goto out;	
	};
	retval = fixed_size_llseek(filp, offset, whence, size_buf);
		if (retval == -EINVAL) {
			goto out;
		}
out:
	mutex_unlock(&dev->lock);
	return retval;
}
ssize_t aesd_read(struct file *filp, char __user *buf, size_t count,
                loff_t *f_pos)
	{

    struct aesd_buffer_entry *entry;
    ssize_t entry_offset, retval = 0;
    uint8_t index;

    PDEBUG("read %zu bytes with offset %lld",count,*f_pos);
    struct aesd_dev *dev = (struct aesd_dev *)filp->private_data;
    struct aesd_circular_buffer *circ_buf = &dev->circular_buff;
    if (!count) {
	return retval;
    }
    if (!buf) {
	return -EINVAL;
    }
    index = circ_buf->out_offs;

	if (mutex_lock_interruptible(&dev->lock) == -EINTR) {
		return -EINTR;
	}
	entry = aesd_circular_buffer_find_entry_offset_for_fpos(circ_buf, *f_pos, &entry_offset);
		if (!entry) {
			goto out;
			return retval;
		}
	count < entry->size - entry_offset ? (retval = count) : (retval = entry->size - entry_offset) ;

	mutex_unlock(&dev->lock);
    	if (copy_to_user(buf, entry->buffptr + entry_offset, retval)) {
		retval = -EFAULT;
		goto out;

	}
	*f_pos += retval;;
	

    /**
     * TODO: handle read
     */

    return retval;
out:
    mutex_unlock(&dev->lock);
    return retval;
}

ssize_t aesd_write(struct file *filp, const char __user *buf, size_t count,
                loff_t *f_pos)
{
    struct aesd_buffer_entry *entry;

    struct aesd_circular_buffer *circ_buf;
    struct aesd_dev *dev;
    long cpy_len;
    uint8_t index;
    ssize_t retval = -ENOMEM;
	
    dev = filp->private_data;

	    if (count >= KMALLOC_MAX_SIZE) {
		return -EOVERFLOW;
	    }
	    if (!count) {
		return 0;
	    } 
	    if (!buf) {
		return -EINVAL;
	    }
    if (mutex_lock_interruptible(&dev->lock) == -EINTR) {
	return -EINTR;
    }
    circ_buf = &dev->circular_buff;
    index = circ_buf->in_offs % AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED;
    entry = &circ_buf->entry[index];

	if (circ_buf->full && circ_buf->entry[index].buffptr) {
		if (memchr(circ_buf->entry[index].buffptr, 0x0a, circ_buf->entry[index].size)) {
			kfree(circ_buf->entry[index].buffptr);
			memset(&circ_buf->entry[circ_buf->in_offs], 0, sizeof(struct aesd_buffer_entry));
		}
	}
	if (!(entry->buffptr)) {
		if (!(entry->buffptr = kzalloc(count, GFP_KERNEL))) { 
			retval = -ENOMEM;	
			goto out_mutex;
		};
	}
    if (entry->size) {
	if (!(entry->buffptr = krealloc(entry->buffptr, count + entry->size, GFP_KERNEL))) {
		retval = -ENOMEM;
		goto out_mutex;
	}
    }
    cpy_len = strncpy_from_user(entry->buffptr + entry->size, buf, count);
    	if (cpy_len < 0) {
		retval = cpy_len;
		goto out;
	}
	if (!cpy_len) {
		retval = 0;
		goto out;
	}
    entry->size += cpy_len;
    if (memchr((void *)entry->buffptr, 0x0a, entry->size)) {
    	aesd_circular_buffer_add_entry(circ_buf, entry);
    }
    mutex_unlock(&dev->lock);
    return cpy_len;

out:
    
    kfree(entry->buffptr);
out_mutex:
    entry->buffptr = NULL;
    entry->size = 0;
    mutex_unlock(&dev->lock);
    return retval;

}
struct file_operations aesd_fops = {
    .owner =    THIS_MODULE,
    .read =     aesd_read,
    .write =    aesd_write,
    .open =     aesd_open,
    .release =  aesd_release,
    .unlocked_ioctl = aesd_ioctl,
    .llseek = aesd_llseek
};

static int aesd_setup_cdev(struct aesd_dev *dev)
{
    int err, devno = MKDEV(aesd_major, aesd_minor);

    cdev_init(&dev->cdev, &aesd_fops);
    dev->cdev.owner = THIS_MODULE;
    dev->cdev.ops = &aesd_fops;
    err = cdev_add (&dev->cdev, devno, 1);
    if (err) {
        printk(KERN_ERR "Error %d adding aesd cdev", err);
    }
    return err;
}



int aesd_init_module(void)
{

    dev_t dev = 0;
    int result;

    result = alloc_chrdev_region(&dev, aesd_minor, 1,
            "aesdchar");
    aesd_major = MAJOR(dev);
    if (result < 0) {
        printk(KERN_WARNING "Can't get major %d\n", aesd_major);
        goto out;
    }
    mutex_init(&dev_aesd.lock);
    /**
     * TODO: initialize the AESD specific portion of the device
     */

    result = aesd_setup_cdev(&dev_aesd);

    if( result ) {
        unregister_chrdev_region(dev, 1);
	goto out;
    }
    return result;
	out:
	unregister_chrdev_region(dev, 1);
	return result;
}

void aesd_cleanup_module(void)
{
    uint8_t index;
    dev_t devno = MKDEV(aesd_major, aesd_minor);
    struct aesd_buffer_entry *entry;
    struct aesd_circular_buffer *circ_buf = &dev_aesd.circular_buff;
    AESD_CIRCULAR_BUFFER_FOREACH(entry, circ_buf, index) {
	entry->buffptr ? kfree(entry->buffptr) : entry->buffptr ;
    }
    cdev_del(&dev_aesd.cdev);
    mutex_destroy(&dev_aesd.lock);

    /**
     * TODO: cleanup AESD specific poritions here as necessary
     */

    unregister_chrdev_region(devno, 1);
}



module_init(aesd_init_module);
module_exit(aesd_cleanup_module);
