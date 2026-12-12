#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/bitops.h>
#include <linux/regmap.h>
#include <linux/delay.h>
#include <linux/acpi.h>
#include <linux/of_irq.h>
#include <linux/pm_runtime.h>
#include "imu_calibrator.h"

struct imu_calib_data {
	int status;
	int counter;
	int x;
	int y;
	int z;
};

static struct imu_calib_data calib_acce_data = {0};
static struct imu_calib_data calib_gyro_data = {0};

static struct imu_calib_data* imu_calibrator_get_pointer(int type)
{
	struct imu_calib_data *pdata;

	switch (type) {
	case IMU_CALIBRATOR_TYPE_ACCE:
		pdata = &calib_acce_data;
		break;
	case IMU_CALIBRATOR_TYPE_GYRO:
		pdata = &calib_gyro_data;
		break;
	default:
		pdata = NULL;
	}
	return pdata;
}

static int imu_calibrator_set_status(int type, int status)
{
	int ret = IMU_CALIBRATOR_STATUS_ERROR;
	struct imu_calib_data *pdata;

	pdata = imu_calibrator_get_pointer(type);
	if (pdata) {
		memset(pdata, 0, sizeof(struct imu_calib_data));
		pdata->status = status;
		ret = pdata->status;
	}
	return ret;
}

static int imu_calibrator_process(struct device *dev, int type, int32_t x, int32_t y, int32_t z)
{
	struct imu_calib_data *pdata;

	if (dev == NULL) {
		return IMU_CALIBRATOR_STATUS_ERROR;
	}
	pdata = imu_calibrator_get_pointer(type);
	if (pdata == NULL) {
		return IMU_CALIBRATOR_STATUS_ERROR;
	}
	if (pdata->status != IMU_CALIBRATOR_STATUS_PROCESSING) {
		return pdata->status;
	}
	if (pdata->counter < 2) {
		pdata->counter += 1;
		return pdata->status;
	}
	pdata->x += x;
	pdata->y += y;
	pdata->z += z;
	pdata->counter += 1;
	dev_info(dev, "imu[%d] calibrator cnt=%d,x=%d,y=%d,z=%d\n",
		type, pdata->counter, x, y, z);
	if (pdata->counter < 22) {
		return pdata->status;
	}
	pdata->counter = pdata->counter - 2;
	pdata->x /= pdata->counter;
	pdata->y /= pdata->counter;
	pdata->z /= pdata->counter;
	pdata->status = IMU_CALIBRATOR_STATUS_FINISH;
	dev_info(dev, "imu[%d] calibrator finish,x=%d,y=%d,z=%d\n",
		type, pdata->x, pdata->y, pdata->z);
	return pdata->status;
}

static int imu_calibrator_getresult(int type, int32_t *x, int32_t *y, int32_t *z)
{
	struct imu_calib_data *pdata;

	pdata = imu_calibrator_get_pointer(type);
	if (pdata == NULL || x == NULL || y == NULL || z == NULL) {
		return IMU_CALIBRATOR_STATUS_ERROR;
	}
	if (pdata->status == IMU_CALIBRATOR_STATUS_FINISH) {
		(*x) = pdata->x;
		(*y) = pdata->y;
		(*z) = pdata->z;
	}
	return pdata->status;
}

int imu_acce_calibrator_start(void)
{
	return imu_calibrator_set_status(
		IMU_CALIBRATOR_TYPE_ACCE, IMU_CALIBRATOR_STATUS_PROCESSING);
}

int imu_gyro_calibrator_start(void)
{
	return imu_calibrator_set_status(
		IMU_CALIBRATOR_TYPE_GYRO, IMU_CALIBRATOR_STATUS_PROCESSING);
}

int imu_acce_calibrator_stop(void)
{
	return imu_calibrator_set_status(
		IMU_CALIBRATOR_TYPE_ACCE, IMU_CALIBRATOR_STATUS_NONE);
}

int imu_gyro_calibrator_stop(void)
{
	return imu_calibrator_set_status(
		IMU_CALIBRATOR_TYPE_GYRO, IMU_CALIBRATOR_STATUS_NONE);
}

int imu_acce_calibrator_process(struct device *dev, int32_t x, int32_t y, int32_t z)
{
	return imu_calibrator_process(dev, IMU_CALIBRATOR_TYPE_ACCE, x, y, z);
}

int imu_gyro_calibrator_process(struct device *dev, int32_t x, int32_t y, int32_t z)
{
	return imu_calibrator_process(dev, IMU_CALIBRATOR_TYPE_GYRO, x, y, z);
}

int imu_acce_calibrator_getresult(int32_t *x, int32_t *y, int32_t *z)
{
	return imu_calibrator_getresult(IMU_CALIBRATOR_TYPE_ACCE, x, y, z);
}

int imu_gyro_calibrator_getresult(int32_t *x, int32_t *y, int32_t *z)
{
	return imu_calibrator_getresult(IMU_CALIBRATOR_TYPE_GYRO, x, y, z);
}