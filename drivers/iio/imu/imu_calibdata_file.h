#ifndef IMU_CALIB_DATA_FILE_H
#define IMU_CALIB_DATA_FILE_H

enum imu_type {
	IMU_TYPE_ACCE = 0,
	IMU_TYPE_GYRO = 1
};

int imu_read_calibration_file(int *px, int *py, int *pz, int type);
int imu_write_calibration_file(int x, int y, int z, int type);
int imu_calibdata_is_in_range(int x, int y, int z, int range_max);
#endif /* IMU_CALIB_DATA_IN_FILE_H */
