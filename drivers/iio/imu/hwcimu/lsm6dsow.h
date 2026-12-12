#ifndef __LSM6DSOW_H__
#define __LSM6DSOW_H__

#include "../imu.h"

#define LSM6DSOW_REG_FUNC_CFG_ACCESS      0x01
#define LSM6DSOW_REG_PIN_CTRL             0x02
#define LSM6DSOW_REG_FIFO_CTRL1           0x07
#define LSM6DSOW_REG_FIFO_CTRL2           0x08
#define LSM6DSOW_REG_FIFO_CTRL3           0x09
#define LSM6DSOW_REG_FIFO_CTRL4           0x0A
#define LSM6DSOW_REG_INT1_CTRL            0x0D
#define LSM6DSOW_REG_INT2_CTRL            0x0E
#define LSM6DSOW_REG_WHOAMI               0x0F
#define LSM6DSOW_REG_CTRL1_XL             0x10
#define LSM6DSOW_REG_CTRL2_G              0x11
#define LSM6DSOW_REG_CTRL3_C              0x12
#define LSM6DSOW_REG_CTRL4_C              0x13
#define LSM6DSOW_REG_CTRL5_C              0x14
#define LSM6DSOW_REG_CTRL6_C              0x15
#define LSM6DSOW_REG_CTRL7_G              0x16
#define LSM6DSOW_REG_CTRL8_XL             0x17
#define LSM6DSOW_REG_CTRL9_XL             0x18
#define LSM6DSOW_REG_CTRL10_C             0x19
#define LSM6DSOW_REG_ALL_INT_SRC          0x1A
#define LSM6DSOW_REG_WAKE_UP_SRC          0x1B
#define LSM6DSOW_REG_STATUS_REG           0x1E
#define LSM6DSOW_REG_OUTX_L_G             0x22
#define LSM6DSOW_REG_OUTX_H_G             0x23
#define LSM6DSOW_REG_OUTY_L_G             0x24
#define LSM6DSOW_REG_OUTY_H_G             0x25
#define LSM6DSOW_REG_OUTZ_L_G             0x26
#define LSM6DSOW_REG_OUTZ_H_G             0x27
#define LSM6DSOW_REG_OUTX_L_A             0x28
#define LSM6DSOW_REG_OUTX_H_A             0x29
#define LSM6DSOW_REG_OUTY_L_A             0x2A
#define LSM6DSOW_REG_OUTY_H_A             0x2B
#define LSM6DSOW_REG_OUTZ_L_A             0x2C
#define LSM6DSOW_REG_OUTZ_H_A             0x2D

#define LSM6DSOW_CHIP_ID                  0x6C

int lsm6dsow_read_id(void *ctrbp);
int lsm6dsow_mode_set(void *ctrbp, int mode);
int lsm6dsow_chip_init(void *ctrbp);
int lsm6dsow_read_acce_raw(void *ctrbp, void *rawdatap);
int lsm6dsow_read_gyro_raw(void *ctrbp, void *rawdatap);
int lsm6dsow_read_asix_one(void *ctrbp, int addr, int *datap);
struct imu_info * lsm6dsow_chip_probe(struct imu_ctrb *ctrb);
#endif
