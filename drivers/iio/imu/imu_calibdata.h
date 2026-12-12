#ifndef __IMU_CALIBDATA_H__
#define __IMU_CALIBDATA_H__

#include <linux/module.h>
#include <linux/sensor-dev.h>

int imu_acce_calibdata_read(struct device *dev, int *calibrated, int *x, int *y, int *z);
int imu_acce_calibdata_write(struct device *dev, int calibrated, int x, int y, int z);

int imu_gyro_calibdata_read(struct device *dev, int *calibrated, int *x, int *y, int *z);
int imu_gyro_calibdata_write(struct device *dev, int calibrated, int x, int y, int z);

#endif
