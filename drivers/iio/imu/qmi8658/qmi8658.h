/* SPDX-License-Identifier: GPL-2.0 */

#ifndef __QMI8658_H
#define __QMI8658_H

#include <linux/ioctl.h>

/* QMI8658 registers */
#define QMI8658_REG_WHO_AM_I		0x00
#define QMI8658_REG_VERSION		0x01
#define QMI8658_REG_CTRL1		0x02
#define QMI8658_REG_CTRL2		0x03
#define QMI8658_REG_CTRL3		0x04
#define QMI8658_REG_CTRL4		0x05
#define QMI8658_REG_CTRL5		0x06
#define QMI8658_REG_CTRL6		0x07
#define QMI8658_REG_CTRL7		0x08
#define QMI8658_REG_CTRL8		0x09
#define QMI8658_REG_CTRL9		0x0a
#define QMI8658_REG_CAL1_L		0x0b
#define QMI8658_REG_CAL1_H		0x0c
#define QMI8658_REG_CAL2_L		0x0d
#define QMI8658_REG_CAL2_H		0x0e
#define QMI8658_REG_CAL3_L		0x0f
#define QMI8658_REG_CAL3_H		0x10
#define QMI8658_REG_CAL4_L		0x11
#define QMI8658_REG_CAL4_H		0x12
#define QMI8658_REG_FIFO_WM		0x13
#define QMI8658_REG_FIFO_CTRL		0x14
#define QMI8658_REG_FIFO_COUNT		0x15
#define QMI8658_REG_FIFO_STATUS		0x16
#define QMI8658_REG_FIFO_DATA		0x17
#define QMI8658_REG_STATUSINT		0x2d
#define QMI8658_REG_STATUS0		0x2e
#define QMI8658_REG_STATUS1		0x2f
#define QMI8658_REG_ACC_XOUT_LSB	0x35
#define QMI8658_REG_ACC_XOUT_MSB	0x36
#define QMI8658_REG_ACC_YOUT_LSB	0x37
#define QMI8658_REG_ACC_YOUT_MSB	0x38
#define QMI8658_REG_ACC_ZOUT_LSB	0x39
#define QMI8658_REG_ACC_ZOUT_MSB	0x3a
#define QMI8658_REG_GYR_XOUT_LSB	0x3b
#define QMI8658_REG_GYR_XOUT_MSB	0x3c
#define QMI8658_REG_GYR_YOUT_LSB	0x3d
#define QMI8658_REG_GYR_YOUT_MSB	0x3e
#define QMI8658_REG_GYR_ZOUT_LSB	0x3f
#define QMI8658_REG_GYR_ZOUT_MSB	0x40
#define QMI8658_REG_RESET		0x60

/* QMI8658 CTRL7 Enable Sensors and Configure Data Reads Register */
#define QMI8658_SYNC_SAMPLE_MASK	(0x01 << 7)
#define QMI8658_SYNC_SAMPLE_DISABLE	(0x00 << 7)
#define QMI8658_SYNC_SAMPLE_ENABLE	(0x01 << 7)

#define QMI8658_GYRO_ENABLE_MASK	(0x01 << 1)
#define QMI8658_GYRO_DISABLE		(0x00 << 1)
#define QMI8658_GYRO_ENABLE		(0x01 << 1)

#define QMI8658_ACC_ENABLE_MASK		(0x01 << 0)
#define QMI8658_ACC_DISABLE		(0x00 << 0)
#define QMI8658_ACC_ENABLE		(0x01 << 0)

/* QMI8658 CTRL8 Motion Detection Control Register */
#define QMI8658_CTRL9_HS_TYPE_MASK	(0x07 << 0)
#define QMI8658_CTRL9_HS_INT1		(0x07 << 0)
#define QMI8658_CTRL9_HS_STATUSINT	(0x07 << 1)

/* QMI8658 STATUSINT Sensor Data Available and Lock Register */
#define QMI8658_CTRL9_CMD_NC		(0x00 << 7)
#define QMI8658_CTRL9_CMD_DONE		(0x01 << 7)
#define QMI8658_DATA_NOT_LOCKED		(0x00 << 1)
#define QMI8658_DATA_LOCKED		(0x01 << 1)
#define QMI8658_DATA_NOT_AVAIL		(0x00 << 0)
#define QMI8658_DATA_AVAIL		(0x01 << 0)

/* QMI8658 Ctrl9 command */
#define QMI8658_CRTL9_ACK		0x00
#define QMI8658_CRTL9_RST_FIFO		0x04
#define QMI8658_CRTL9_REQ_FIFO		0x05
#define QMI8658_CRTL9_REQ_MOTION	0x0e
#define QMI8658_CRTL9_CLC_SEN		0xa2

/* QMI8658 acc range */
#define QMI8658_ACC_RANGE_2G		(0x00 << 4) /* +/- 2g range */
#define QMI8658_ACC_RANGE_4G		(0x01 << 4) /* +/- 4g range */
#define QMI8658_ACC_RANGE_8G		(0x02 << 4) /* +/- 8g range */
#define QMI8658_ACC_RANGE_16G		(0x03 << 4) /* +/- 16g range */

/* QMI8658 gyr range */
#define QMI8658_GYR_RANGE_16DPS		(0x00 << 4) /* +/-16 dps */
#define QMI8658_GYR_RANGE_32DPS		(0x01 << 4) /* +/-32 dps */
#define QMI8658_GYR_RANGE_64DPS		(0x02 << 4) /* +/-64 dps */
#define QMI8658_GYR_RANGE_128DPS	(0x03 << 4) /* +/-128 dps */
#define QMI8658_GYR_RANGE_256DPS	(0x04 << 4) /* +/-256 dps */
#define QMI8658_GYR_RANGE_512DPS	(0x05 << 4) /* +/-512 dps */
#define QMI8658_GYR_RANGE_1024DPS	(0x06 << 4) /* +/-1024 dps */
#define QMI8658_GYR_RANGE_2048DPS	(0x07 << 4) /* +/-2048 dps */

/* QMI8658 a,g odr */
#define QMI8658_ODR_MASK		GENMASK(3, 0)
#define QMI8658_ODR_30HZ_REG_VALUE	0x08 /* 1.5625 Hz (640 ms) */
#define QMI8658_ODR_59HZ_REG_VALUE	0x07 /* 3.125 Hz (320 ms) */
#define QMI8658_ODR_118HZ_REG_VALUE	0x06 /* 6.25 Hz (160 ms) */
#define QMI8658_ODR_235HZ_REG_VALUE	0x05 /* 12.5 Hz (80 ms) */
#define QMI8658_ODR_470HZ_REG_VALUE	0x04 /* 25 Hz (40 ms) */

/* QMI8658 FIFO Watermark Register */
#define QMI8658_FIFO_MAX_WTM		0xff

/* QMI8658 FIFO Control Register */
#define QMI8658_FIFO_RD_MODE_MASK	(0x01 << 7)
#define QMI8658_FIFO_WRITE_MODE		(0x00 << 7)
#define QMI8658_FIFO_READ_MODE		(0x01 << 7)

#define QMI8658_FIFO_SIZE_16_SMPL	(0x00 << 2)
#define QMI8658_FIFO_SIZE_32_SMPL	(0x01 << 2)
#define QMI8658_FIFO_SIZE_64_SMPL	(0x02 << 2)
#define QMI8658_FIFO_SIZE_128_SMPL	(0x03 << 2)

#define QMI8658_FIFO_MODE_MASK		GENMASK(1, 0)
#define QMI8658_FIFO_MODE_BYPASS	(0x00 << 0)
#define QMI8658_FIFO_MODE_FIFO		(0x01 << 0)
#define QMI8658_FIFO_MODE_STREAM	(0x02 << 0)

/* QMI8658 FIFO Sample Count Register */
#define QMI8658_FIFO_SMPL_CNT_LSB_MSK	GENMASK(7, 0)

/* QMI8658 FIFO Status Register */
#define QMI8658_FIFO_FULL		(0x01 << 7)
#define QMI8658_FIFO_WTM_HIT		(0x01 << 6)
#define QMI8658_FIFO_OVERFLOW		(0x01 << 5)
#define QMI8658_FIFO_NOT_EMPTY		(0x01 << 4)

#define QMI8658_FIFO_SMPL_CNT_MSB_MSK	GENMASK(1, 0)

/* QMI8658 function default configurations */
#define QMI8658_ADDR_AI_BE		0x7C // 0x60
#define QMI8658_SW_RESET		0xB0
#define QMI8658_MOTION_HS		0x80
#define QMI8658_ACC_RANGE_DEF		0x20 // ±8g
#define QMI8658_GYRO_RANGE_DEF		0x70 // ±2048dps
#define QMI8658_WM_DEF			0x05 // watermark 5
#define QMI8658_FIFO_CTRL_STBY		0x00 // fifo standby
#define QMI8658_FIFO_CTRL_DEF		0x0d // 64 samples,fifo mode
#define QMI8658_DATE_READY_OFF		0x20 // disable data ready int
#define QMI8658_FIFO_MAX_LENGTH		0x40

#define QMI8658_CHIP_ID			0x05
#define QMI8658_PRECISION		16

enum qmi8658_sensor_id {
	QMI8658_ACC = 0,
	QMI8658_GYRO,
	QMI8658_NUM_SENSORS /* must be last */,
};

#define QMI8658_FIFO_MIN_SMPL_LENGTH 6
#define QMI8658_FIFO_MAX_SMPL_LENGTH (6 * 10)

/*
 * Ensure correct naturally aligned timestamp.
 * Note that the read will put garbage data into
 * the padding but this should not be a problem
 */
struct qmi8658_sample {
	s16 channels[3];
	s64 ts __aligned(8);
};

struct qmi8658_data {
	struct device *dev;
	struct regmap *regmap;
	struct iio_dev *iio_devs[QMI8658_NUM_SENSORS];
	struct mutex lock;
	struct timespec64 fifo_reset_ts;
	unsigned long active_sensors;
	unsigned int active_ids[QMI8658_NUM_SENSORS];
	unsigned int active_num;
	unsigned int fifo_mode;
	unsigned int odr;
	unsigned int watermark;
	unsigned int max_watermark;
	int irq;
	bool fifo_enabled;
	bool fifo_reset;
	bool ss_enabled;
};

struct qmi8658_sensor {
	char name[32];
	enum qmi8658_sensor_id id;
	struct qmi8658_data *data;
	unsigned int odr;
	int calibrated;
	struct {
		s32 x;
		s32 y;
		s32 z;
	} offset;
};

int qmi8658_core_probe(struct device *dev, struct regmap *regmap, int irq,
		       bool use_spi);
int qmi8658_chip_init(struct qmi8658_data *data, bool use_spi);
int qmi8658_fifo_pre_setup(struct qmi8658_data *data, unsigned int odr);
int qmi8658_fifo_post_setup(struct qmi8658_data *data);

#endif
