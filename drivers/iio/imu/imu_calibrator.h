#ifndef IMU_CALIBRATOR_H
#define IMU_CALIBRATOR_H

enum imu_calibrator_type {
	IMU_CALIBRATOR_TYPE_NONE = 0,
	IMU_CALIBRATOR_TYPE_ACCE = 1,
	IMU_CALIBRATOR_TYPE_GYRO = 2
};

enum imu_calibrator_status {
	IMU_CALIBRATOR_STATUS_ERROR = -1,
	IMU_CALIBRATOR_STATUS_NONE = 0,
	IMU_CALIBRATOR_STATUS_PROCESSING = 1,
	IMU_CALIBRATOR_STATUS_FINISH = 2,
};

int imu_acce_calibrator_start(void);
int imu_acce_calibrator_stop(void);
int imu_acce_calibrator_process(struct device *dev, int32_t x, int32_t y, int32_t z);
int imu_acce_calibrator_getresult(int32_t *x, int32_t *y, int32_t *z);

int imu_gyro_calibrator_start(void);
int imu_gyro_calibrator_stop(void);
int imu_gyro_calibrator_process(struct device *dev, int32_t x, int32_t y, int32_t z);
int imu_gyro_calibrator_getresult(int32_t *x, int32_t *y, int32_t *z);
#endif /* IMU_CALIBRATOR_H */
