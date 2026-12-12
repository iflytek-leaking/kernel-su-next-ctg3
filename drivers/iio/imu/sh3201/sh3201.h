/* SPDX-License-Identifier: GPL-2.0 */

#ifndef __SH3201_H
#define __SH3201_H

/* Registers. */
#define SH3201_REG_ACC_DATA_XL		0x00
#define SH3201_REG_ACC_DATA_XH		0x01
#define SH3201_REG_ACC_DATA_YL		0x02
#define SH3201_REG_ACC_DATA_YH		0x03
#define SH3201_REG_ACC_DATA_ZL		0x04
#define SH3201_REG_ACC_DATA_ZH		0x05
#define SH3201_REG_GYRO_DATA_XL		0x06
#define SH3201_REG_GYRO_DATA_XH		0x07
#define SH3201_REG_GYRO_DATA_YL		0x08
#define SH3201_REG_GYRO_DATA_YH		0x09
#define SH3201_REG_GYRO_DATA_ZL		0x0a
#define SH3201_REG_GYRO_DATA_ZH		0x0b
#define SH3201_REG_INT_STATUS0		0x16
#define SH3201_REG_INT_STATUS1		0x17
#define SH3201_REG_INT_STATUS2		0x18
#define SH3201_REG_INT_STATUS3		0x19
#define SH3201_REG_INT_STATUS4		0x1A
#define SH3201_REG_DEVICE_ID		0x1f
#define SH3201_REG_ACC_CONF0		0x20
#define SH3201_REG_ACC_CONF1		0x21
#define SH3201_REG_ACC_CONF2		0x22
#define SH3201_REG_ACC_CONF3		0x23
#define SH3201_REG_GYRO_CONF0		0x24
#define SH3201_REG_GYRO_CONF1		0x25
#define SH3201_REG_GYRO_CONF2		0x26
#define SH3201_REG_GYRO_CONF3		0x27
#define SH3201_REG_RESV_2B		0x2b
#define SH3201_REG_INT_ENABLE0		0x40
#define SH3201_REG_INT_ENABLE1		0x41
#define SH3201_REG_INT_CONF		0x42
#define SH3201_REG_INT_LIMIT		0x43
#define SH3201_REG_ORIEN_INTCONF0	0x44
#define SH3201_REG_INT_PIN_MAP0		0x66
#define SH3201_REG_INT_PIN_MAP1		0x67
#define SH3201_REG_RESV_6A		0x6a
#define SH3201_REG_RESV_75		0x75
#define SH3201_REG_RESV_80		0x80
#define SH3201_REG_RESV_B9		0xb9
#define SH3201_REG_RESV_BA		0xba
#define SH3201_REG_RESV_BB		0xbb
#define SH3201_REG_RESV_CE		0xce
#define SH3201_REG_RESV_D3		0xd3
#define SH3201_REG_RESV_D5		0xd5
#define SH3201_REG_RESV_D6		0xd6
#define SH3201_REG_RESV_D7		0xd7
#define SH3201_REG_RESV_DD		0xdd

/* Device ID */
#define	SH3201_DEVICE_ID		0x63

/* ACC CONFIG 0 */
#define SH3201_ACC_LOW_POWER_MODE	(0x01 << 7)
#define SH3201_ACC_NORMAL_MODE		(0x00 << 7)
#define SH3201_ACC_ADC_DITHER_EN	(0x01 << 6)
#define SH3201_ACC_ADC_DITHER_DIS	(0x00 << 6)
#define SH3201_ACC_CLOCK_INVERTOR_EN	(0x01 << 5)
#define SH3201_ACC_CLOCK_INVERTOR_DIS	(0x00 << 5)
#define SH3201_ACC_CONF0_BIT4		(0x01 << 4)
#define SH3201_ACC_CONF0_BIT3		(0x01 << 3)
#define SH3201_ACC_CONF0_BIT2		(0x01 << 2)
#define SH3201_ACC_BYPASS_EN		(0x01 << 1)
#define SH3201_ACC_BYPASS_DIS		(0x00 << 1)
#define SH3201_ACC_FILTER_EN		(0x01 << 0)
#define SH3201_ACC_FILTER_DIS		(0x00 << 0)

/* ACC CONFIG 1 */
#define SH3201_ACC_ODR_1000HZ		(0x00)
#define SH3201_ACC_ODR_500HZ		(0x01)
#define SH3201_ACC_ODR_250HZ		(0x02)
#define SH3201_ACC_ODR_125HZ		(0x03)
#define SH3201_ACC_ODR_63HZ		(0x04)
#define SH3201_ACC_ODR_31HZ		(0x05)
#define SH3201_ACC_ODR_16HZ		(0x06)
#define SH3201_ACC_ODR_2000HZ		(0x08)
#define SH3201_ACC_ODR_4000HZ		(0x09)
#define SH3201_ACC_ODR_8000HZ		(0x0A)

/* ACC CONFIG 2 */
#define SH3201_ACC_CONF2_BIT7		(0x01 << 7)
#define SH3201_ACC_ODRX040		(0x00)
#define SH3201_ACC_ODRX025		(0x01)
#define SH3201_ACC_ODRX011		(0x02)
#define SH3201_ACC_ODRX004		(0x03)
#define SH3201_ACC_ODRX002		(0x04)

/* ACC CONFIG 3 */
#define SH3201_ACC_RANGE_2G		(0x00)
#define SH3201_ACC_RANGE_4G		(0x01)
#define SH3201_ACC_RANGE_8G		(0x02)
#define SH3201_ACC_RANGE_16G		(0x03)

/* GYRO CONFIG 0 */
#define SH3201_GYRO_FILTER_EN		(0x01)
#define SH3201_GYRO_FILTER_DIS		(0x00)
#define SH3201_GYRO_BYPASS_EN		(0x02)
#define SH3201_GYRO_BYPASS_DIS		(0x00)
#define SH3201_GYRO_OFF_INACT   	(0x80)
#define SH3201_GYRO_ON_INACT    	(0x00)

/* GYRO CONFIG 1 */
#define SH3201_GYRO_ODR_800HZ		(0x00)
#define SH3201_GYRO_ODR_400HZ		(0x01)
#define SH3201_GYRO_ODR_200HZ		(0x02)
#define SH3201_GYRO_ODR_100HZ		(0x03)
#define SH3201_GYRO_ODR_50HZ		(0x04)
#define SH3201_GYRO_ODR_25HZ		(0x05)
#define SH3201_GYRO_ODR_1600HZ		(0x08)
#define SH3201_GYRO_ODR_3200HZ		(0x09)
#define SH3201_GYRO_ODR_6400HZ		(0x0A)
#define SH3201_GYRO_ODR_12800HZ		(0x0B)
#define SH3201_GYRO_ODR_25600HZ		(0x0C)

/* GYRO CONFIG 3 */
#define SH3201_GYRO_RANGE_125		(0x02)
#define SH3201_GYRO_RANGE_250		(0x03)
#define SH3201_GYRO_RANGE_500		(0x04)
#define SH3201_GYRO_RANGE_1000		(0x05)
#define SH3201_GYRO_RANGE_2000		(0x06)

/* GYRO CONFIG 2 */
#define SH3201_GYRO_ODRX00		(0x00)
#define SH3201_GYRO_ODRX01		(0x01)
#define SH3201_GYRO_ODRX02		(0x02)
#define SH3201_GYRO_ODRX03		(0x03)

/* INT CONF */
#define SH3201_INT0_LEVEL_LOW		(0x01 << 7)
#define SH3201_INT0_LEVEL_HIGH		(0x00 << 7)
#define SH3201_INT_NO_LATCH		(0x01 << 6)
#define SH3201_INT_LATCH		(0x00 << 6)
#define SH3201_INT1_LEVEL_LOW		(0x01 << 5)
#define SH3201_INT1_LEVEL_HIGH		(0x00 << 5)
#define SH3201_INT_CLEAR_ANY		(0x01 << 4)
#define SH3201_INT_CLEAR_STATUS	    	(0x00 << 4)
#define SH3201_INT1_NORMAL	    	(0x01 << 2)
#define SH3201_INT1_OD			(0x00 << 2)
#define SH3201_INT0_NORMAL		(0x01 << 0)
#define SH3201_INT0_OD			(0x00 << 0)

/* INT ENABLE 1 */
#define SH3201_INT_LOWG			(0x01 << 7)
#define SH3201_INT_HIGHG		(0x01 << 6)
#define SH3201_INT_INACT		(0x01 << 5)
#define SH3201_INT_ACT			(0x01 << 4)
#define SH3201_INT_DOUBLE_TAP	  	(0x01 << 3)
#define SH3201_INT_SINGLE_TAP	  	(0x01 << 2)
#define SH3201_INT_FLAT			(0x01 << 1)
#define SH3201_INT_ORIENTATION		(0x01 << 0)

/* INT ENABLE 1 */
#define SH3201_INT_FIFO_WATERMARK	(0x01 << 3)
#define SH3201_INT_GYRO_READY		(0x01 << 2)
#define SH3201_INT_ACC_READY		(0x01 << 1)
#define SH3201_INT_FREE_FALL		(0x01 << 0)

/* Power Modes */
/* Initial power state. */
#define SH3201_POWER_INIT		0x00
/* Power on accel and gyro. */
#define SH3201_POWER_NORMAL		0x01
/* Only Power on accel in high performance. */
#define SH3201_POWER_ACC_HP		0x02
/* Power down accel and gyro. */
#define SH3201_POWER_DOWN		0x03

enum sh3201_sensor_id {
	SH3201_ACC = 0,
	SH3201_GYRO,
	SH3201_NUM_SENSORS /* must be last */,
};

enum imu_position_id {
	IMU_P_D_0	= 0,
	IMU_P_D_90	= 1,
	IMU_P_D_180	= 2,
	IMU_P_D_270	= 3,
	IMU_D_MAX
};

/*
 * Ensure correct naturally aligned timestamp.
 * Note that the read will put garbage data into
 * the padding but this should not be a problem
 */
struct sh3201_sample {
	s16 channels[3];
	s64 ts __aligned(8);
};

/* reas interrupt status regs can clear interupt flag on irq */
struct sh3201_int_status {
	u8 status0;
	u8 status1;
	u8 status2;
	u8 status3;
	u8 status4;
};

struct sh3201_data {
	struct device *dev;
        struct regmap *regmap;
	struct iio_dev *iio_devs[SH3201_NUM_SENSORS];
	struct mutex power_lock;
	int irq;
	int mode;
	bool irq_enable;
	int position;
};

struct sh3201_sensor {
	char name[32];
	enum sh3201_sensor_id id;
	struct sh3201_data *data;
	unsigned int odr;
	int calibrated;
	struct {
		s32 x;
		s32 y;
		s32 z;
	} offset;
};

int sh3201_chip_init(struct sh3201_data *data, bool use_spi);
int sh3201_core_probe(struct device *dev, struct regmap *regmap, int irq,
		      bool use_spi);
int sh3201_set_power_mode(struct sh3201_data *data, int mode);
int sh3201_irq_regs_cfg(struct sh3201_data *data, int irq_type);
#endif
