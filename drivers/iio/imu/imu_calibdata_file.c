#include <linux/uaccess.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/atomic.h>
#include <linux/gpio.h>
#include <linux/miscdevice.h>
#include <linux/input.h>
#include <linux/fs.h>
#include <linux/kthread.h>
#include <linux/types.h>
#include <linux/err.h>
#include <linux/sched.h>
#include <linux/delay.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/compat.h>
#include <linux/ktime.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/time.h>
#include <linux/rtc.h>
#include "imu_calibdata_file.h"

#define IMU_CALIBDATA_ACCE_PATH "/mnt/vendor/productinfo/imu_calib_data_acce"
#define IMU_CALIBDATA_GYRO_PATH "/mnt/vendor/productinfo/imu_calib_data_gyro"
#define IMU_CALIBDATA_RECORD_PATH "/mnt/vendor/productinfo/imu_calib_data_record"
#define IMU_CALIBDATA_FORMAT "calibdata=%d,%d,%d,"
#define IMU_DATE_FORMAT "time=%02d-%02d-%02d %02d:%02d\n"
#define IMU_CALIBDATA_BUF_SIZE 100

int imu_read_calibration_file(int *px, int *py, int *pz, int type)
{
	int ret = -1;
	loff_t pos = 0;
	mm_segment_t fs;
	struct file *pfile = NULL;
	char buf[IMU_CALIBDATA_BUF_SIZE] = { 0 };

	if (!px || !py || !pz) {
		return -1;
	}

	if (type == IMU_TYPE_ACCE) {
		pfile = filp_open(IMU_CALIBDATA_ACCE_PATH, O_RDONLY, 0666);
	} else if (type == IMU_TYPE_GYRO) {
		pfile = filp_open(IMU_CALIBDATA_GYRO_PATH, O_RDONLY, 0666);
	} else {
		pfile = NULL;
	}

	if (pfile != NULL && !IS_ERR(pfile)) {
		fs = get_fs();
		set_fs(KERNEL_DS);
		ret = vfs_read(pfile, buf, IMU_CALIBDATA_BUF_SIZE, &pos);
		filp_close(pfile, NULL);
		set_fs(fs);

		if (ret) {
			sscanf(buf, IMU_CALIBDATA_FORMAT, px, py, pz);
			return 0;
		}
	}
	return -1;
}

int imu_write_calibration_file(int x, int y, int z, int type)
{
	mm_segment_t fs;
	struct inode *inode = NULL;
	struct file *pfile = NULL;
	char buf[IMU_CALIBDATA_BUF_SIZE] = { 0 };
	size_t buf_len = 0;
	struct tm tm;
	time64_t local_time;

	local_time = ktime_get_real_seconds();
	time64_to_tm(local_time, 8, &tm);

	buf_len = snprintf(buf, IMU_CALIBDATA_BUF_SIZE, IMU_CALIBDATA_FORMAT, x, y, z);
	buf_len += snprintf(buf + buf_len, IMU_CALIBDATA_BUF_SIZE - buf_len, IMU_DATE_FORMAT,
				tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);

	if (type == IMU_TYPE_ACCE) {
		pfile = filp_open(IMU_CALIBDATA_ACCE_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	} else if (type == IMU_TYPE_GYRO) {
		pfile = filp_open(IMU_CALIBDATA_GYRO_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	} else {
		pfile = NULL;
	}

	if (pfile != NULL && buf_len > 0) {
		inode = pfile->f_inode;
		if (inode != NULL) {
			pfile->f_pos = inode->i_size;
			fs = get_fs();
			set_fs(KERNEL_DS);
			vfs_write(pfile, buf, buf_len, &pfile->f_pos);
			set_fs(fs);
		}
		filp_close(pfile, NULL);
		return 0;
	}
	if (pfile != NULL) {
		filp_close(pfile, NULL);
	}
	return -1;
}

int imu_calibdata_is_in_range(int x, int y, int z, int range_max)
{
	int abs_x = 0, abs_y = 0, abs_z = 0;

	abs_x = (x >= 0) ? (x) : (0 - x);
	abs_y = (y >= 0) ? (y) : (0 - y);
	abs_z = (z >= 0) ? (z) : (0 - z);

	if (abs_x > range_max || abs_y > range_max || abs_z > range_max) {
		return -1;
	}
	return 0;
}

