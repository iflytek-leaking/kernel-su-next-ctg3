#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/bitops.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/i2c.h>
#include <linux/gpio.h>
#include <linux/regmap.h>
#include <linux/delay.h>
#include <linux/acpi.h>
#include <linux/of_gpio.h>
#include <linux/of_irq.h>
#include <linux/iio/iio.h>
#include <linux/iio/buffer.h>
#include <linux/iio/trigger.h>
#include <linux/iio/trigger_consumer.h>
#include <linux/iio/triggered_buffer.h>
#include <linux/iio/kfifo_buf.h>
#include <linux/iio/sysfs.h>
#include <linux/iio/events.h>
#include <linux/pm_runtime.h>

#include "lsm6dsow.h"
#include "../imu.h"
#include "../imu_calibdata.h"
#include "../imu_calibrator.h"

#define HWCIMU_CHANNEL(_type, _address, _channel2, _scan_index) \
{ \
	.type = _type, \
	.address = _address, \
	.modified = 1, \
	.channel2 = _channel2, \
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) | \
		BIT(IIO_CHAN_INFO_OFFSET) | BIT(IIO_CHAN_INFO_SCALE), \
	.info_mask_shared_by_all = BIT(IIO_CHAN_INFO_SAMP_FREQ), \
	.info_mask_shared_by_all_available = BIT(IIO_CHAN_INFO_SAMP_FREQ), \
	.scan_index = _scan_index, \
	.scan_type = { \
		.sign = 's', \
		.realbits = 16, \
		.storagebits = 16, \
		.endianness = IIO_LE, \
	}, \
}

static const struct iio_event_spec hwcimu_event = {
	.type = IIO_EV_TYPE_CALIB,
	.dir = IIO_EV_DIR_NONE,
};

#define HWCIMU_ACC_EVENT \
{ \
	.type = IIO_ACCEL, \
	.modified = 0, \
	.scan_index = -1, \
	.indexed = -1, \
	.event_spec = &hwcimu_event, \
	.num_event_specs = 1, \
}

#define HWCIMU_GYRO_EVENT \
{ \
	.type = IIO_ANGL_VEL, \
	.modified = 0, \
	.scan_index = -1, \
	.indexed = -1, \
	.event_spec = &hwcimu_event, \
	.num_event_specs = 1, \
}

static const int lsm6dsow_avail_acc_sample_freqs[] = {125};
static const int lsm6dsow_avail_gyro_sample_freqs[] = {125};

int hwcimu_read_raw(struct iio_dev *indio_dev,
	struct iio_chan_spec const *chan, int *val, int *val2, long mask)
{
	int ret;
	struct imu_sensor *sensor = iio_priv(indio_dev);
	struct imu_ctrb *ctrb = sensor->ctrb;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		ctrb->chipinfo->read_asix_one(ctrb, chan->address, val);
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_SCALE:
		if (sensor->id == IMU_SENSOR_ID_ACCE) {
			*val = 980665ULL;
			*val2 = 100000ULL * 2048;/* scale = 9.8 / 2048 */
		} else if (sensor->id == IMU_SENSOR_ID_GYRO) {
			*val = 314159ULL;
			*val2 = 1800000ULL * 143;/* scale = pi / (180 * 14.3) */
		} else {
			return -EINVAL;
		}
		return IIO_VAL_FRACTIONAL;
	case IIO_CHAN_INFO_OFFSET:
		if (sensor->id == IMU_SENSOR_ID_ACCE) {
			imu_acce_calibdata_read(ctrb->dev,
				&sensor->calibrated, &sensor->offset_x, &sensor->offset_y, &sensor->offset_z);
		} else if (sensor->id == IMU_SENSOR_ID_GYRO) {
			imu_gyro_calibdata_read(ctrb->dev,
				&sensor->calibrated, &sensor->offset_x, &sensor->offset_y, &sensor->offset_z);
		} else {
			return -EINVAL;
		}
		if (chan->channel2 == IIO_MOD_X) {
			*val = sensor->offset_x;
		} else if (chan->channel2 == IIO_MOD_Y) {
			*val = sensor->offset_y;
		} else if (chan->channel2 == IIO_MOD_Z) {
			*val = sensor->offset_z;
		} else {
			return -EINVAL;
		}
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_SAMP_FREQ:
		*val = sensor->odr;
		return IIO_VAL_INT;
	default:
		return -EINVAL;
	}
	return IIO_VAL_INT;
}

int hwcimu_read_avail(struct iio_dev *indio_dev,
	struct iio_chan_spec const *chan, const int **vals, int *type, int *length, long mask)
{
	struct imu_sensor *sensor = iio_priv(indio_dev);

	switch (mask) {
	case IIO_CHAN_INFO_SAMP_FREQ:
		*type = IIO_VAL_INT;
		switch (sensor->id) {
		case IMU_SENSOR_ID_ACCE:
			*vals = lsm6dsow_avail_acc_sample_freqs;
			*length = ARRAY_SIZE(lsm6dsow_avail_acc_sample_freqs);
			return IIO_AVAIL_LIST;
		case IMU_SENSOR_ID_GYRO:
			*vals = lsm6dsow_avail_gyro_sample_freqs;
			*length = ARRAY_SIZE(lsm6dsow_avail_gyro_sample_freqs);
			return IIO_AVAIL_LIST;
		default:
			return -EINVAL;
		}
	default:
		return -EINVAL;
	}
}

int hwcimu_write_raw(struct iio_dev *indio_dev,
	struct iio_chan_spec const *chan, int val, int val2, long mask)
{
	struct imu_sensor *sensor = iio_priv(indio_dev);

	switch (mask) {
	case IIO_CHAN_INFO_SCALE:
		break;
	case IIO_CHAN_INFO_SAMP_FREQ:
		sensor->odr = val;
		break;
	default:
		return -EINVAL;
	}
	return 0;
}

int hwcimu_write_raw_get_fmt(struct iio_dev *indio_dev,
	struct iio_chan_spec const *chan, long mask)
{
	switch (mask) {
	case IIO_CHAN_INFO_SCALE:
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_SAMP_FREQ:
		return IIO_VAL_INT;
	default:
		return -EINVAL;
	}
}

static const struct iio_chan_spec hwcimu_acc_channels[] = {
	HWCIMU_CHANNEL(IIO_ACCEL, 0, IIO_MOD_X, 0),
	HWCIMU_CHANNEL(IIO_ACCEL, 1, IIO_MOD_Y, 1),
	HWCIMU_CHANNEL(IIO_ACCEL, 2, IIO_MOD_Z, 2),
	IIO_CHAN_SOFT_TIMESTAMP(3),
	HWCIMU_ACC_EVENT,
};

static const struct iio_chan_spec hwcimu_gyro_channels[] = {
	HWCIMU_CHANNEL(IIO_ANGL_VEL, 3, IIO_MOD_X, 0),
	HWCIMU_CHANNEL(IIO_ANGL_VEL, 4, IIO_MOD_Y, 1),
	HWCIMU_CHANNEL(IIO_ANGL_VEL, 5, IIO_MOD_Z, 2),
	IIO_CHAN_SOFT_TIMESTAMP(3),
	HWCIMU_GYRO_EVENT,
};

int hwcimu_buffer_preenable(struct iio_dev *indio_dev)
{
	int mode, ret = 0;
	struct imu_sensor *sensor = iio_priv(indio_dev);
	struct imu_ctrb *ctrb = sensor->ctrb;

	if (indio_dev == NULL || sensor == NULL || ctrb == NULL)
		return -1;
	mutex_lock(&ctrb->power_lock);

	switch (sensor->id) {
	case IMU_SENSOR_ID_ACCE:
		mode = iio_buffer_enabled(ctrb->iio_devs[IMU_SENSOR_ID_GYRO]) ?
			IMU_POWER_ACCE_GYRO : IMU_POWER_ACCE_ONLY;
		break;
	case IMU_SENSOR_ID_GYRO:
		mode = IMU_POWER_ACCE_GYRO;
		break;
	default:
		mode = IMU_POWER_MODE_DOWN;
		break;
	}
	ret = ctrb->chipinfo->mode_set(ctrb, mode);

	if (ret == 0 && (mode == IMU_POWER_ACCE_ONLY || mode == IMU_POWER_ACCE_GYRO)) {
		schedule_delayed_work(&ctrb->pollingwork, msecs_to_jiffies(IMU_POLLING_TIME_MS));
	}
	mutex_unlock(&ctrb->power_lock);
	return ret;
}

int hwcimu_buffer_postdisable(struct iio_dev *indio_dev)
{
	int ret = 0, mode = 0;
	struct imu_sensor *sensor = iio_priv(indio_dev);
	struct imu_ctrb *ctrb = sensor->ctrb;

	if (indio_dev == NULL || sensor == NULL || ctrb == NULL)
		return -1;
	mutex_lock(&ctrb->power_lock);

	switch (sensor->id) {
	case IMU_SENSOR_ID_ACCE:
		mode = iio_buffer_enabled(ctrb->iio_devs[IMU_SENSOR_ID_GYRO]) ?
			IMU_POWER_ACCE_GYRO : IMU_POWER_MODE_DOWN;
		break;
	case IMU_SENSOR_ID_GYRO:
		mode = iio_buffer_enabled(ctrb->iio_devs[IMU_SENSOR_ID_ACCE]) ?
			IMU_POWER_ACCE_ONLY : IMU_POWER_MODE_DOWN;
		break;
	default:
		mode = IMU_POWER_MODE_DOWN;
		break;
	}
	ret = ctrb->chipinfo->mode_set(ctrb, mode);
	if (ret == 0 && mode == IMU_POWER_MODE_DOWN) {
		cancel_delayed_work(&ctrb->pollingwork);
	}
	mutex_unlock(&ctrb->power_lock);
	return ret;
}

static const struct iio_buffer_setup_ops hwcimu_buffer_ops = {
	.preenable = hwcimu_buffer_preenable,
	.postdisable = hwcimu_buffer_postdisable,
};

struct iio_dev *hwcimu_alloc_iiodev(struct imu_ctrb *ctrb,
	const struct iio_info *acce_iio_info, const struct iio_info *gyro_iio_info,
	enum imu_sensor_id id, char *name)
{
	struct imu_sensor *sensor;
	struct iio_dev *indio_dev;
	struct iio_buffer *buffer;

	indio_dev = devm_iio_device_alloc(ctrb->dev, sizeof(*sensor));
	if (!indio_dev)
		return NULL;

	buffer = devm_iio_kfifo_allocate(ctrb->dev);
	if (!buffer)
		return NULL;

	iio_device_attach_buffer(indio_dev, buffer);

	indio_dev->modes = INDIO_DIRECT_MODE | INDIO_BUFFER_SOFTWARE;
	indio_dev->setup_ops = &hwcimu_buffer_ops;

	sensor = iio_priv(indio_dev);
	sensor->id = id;
	sensor->ctrb = ctrb;

	switch (id) {
	case IMU_SENSOR_ID_ACCE:
		sensor->odr = lsm6dsow_avail_acc_sample_freqs[0];
		indio_dev->info = acce_iio_info;
		indio_dev->channels = hwcimu_acc_channels;
		indio_dev->num_channels = ARRAY_SIZE(hwcimu_acc_channels);
		scnprintf(sensor->name, sizeof(sensor->name), "%s_accel", name);
		break;
	case IMU_SENSOR_ID_GYRO:
		sensor->odr = lsm6dsow_avail_gyro_sample_freqs[0];
		indio_dev->info = gyro_iio_info;
		indio_dev->channels = hwcimu_gyro_channels;
		indio_dev->num_channels = ARRAY_SIZE(hwcimu_gyro_channels);
		scnprintf(sensor->name, sizeof(sensor->name), "%s_gyro", name);
		break;
	default:
		return NULL;
	}

	indio_dev->name = sensor->name;
	return indio_dev;
}

int hwcimu_iio_push_calib_event(struct iio_dev *indio_dev, int type)
{
	int ret;
	u64 ev;

	if (indio_dev == NULL)
		return -1;
	ev = IIO_UNMOD_EVENT_CODE(type, 0, IIO_EV_TYPE_CALIB, IIO_EV_DIR_NONE);
	ret = iio_push_event(indio_dev, ev, ktime_get_boottime_ns());
	return ret;
}
