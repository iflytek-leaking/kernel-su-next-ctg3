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
#include "hwcimu_iio.h"
#include "../imu.h"
#include "../imu_calibdata.h"
#include "../imu_calibrator.h"

static ssize_t hwcimu_calibrate_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t size)
{
	int ret;
	bool enabled;
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	struct imu_sensor *sensor = iio_priv(indio_dev);
	struct imu_ctrb *ctrb = sensor->ctrb;

	if (kstrtobool(buf, &enabled) || !enabled) {
		return -EINVAL;
	}

	switch (sensor->id) {
	case IMU_SENSOR_ID_ACCE:
		ret = imu_acce_calibrator_start();
		dev_info(ctrb->dev, "acce calibrator start:%d\n", ret);
		break;
	case IMU_SENSOR_ID_GYRO:
		ret = imu_gyro_calibrator_start();
		dev_info(ctrb->dev, "gyro calibrator start:%d\n", ret);
		break;
	default:
		return -EINVAL;
	}
	return size;
}

static IIO_DEVICE_ATTR(in_accel_calibrate, 0200, NULL,
	hwcimu_calibrate_store, 0);

static ssize_t hwcimu_calibclear_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t size)
{
	int ret;
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	struct imu_sensor *sensor = iio_priv(indio_dev);
	struct imu_ctrb *ctrb = sensor->ctrb;

	sensor->calibrated = 0;
	sensor->offset_x = 0;
	sensor->offset_y = 0;
	sensor->offset_z = 0;

	switch (sensor->id) {
	case IMU_SENSOR_ID_ACCE:
		imu_acce_calibdata_write(ctrb->dev, 0, 0, 0, 0);
		hwcimu_iio_push_calib_event(indio_dev, IIO_ACCEL);
		break;
	case IMU_SENSOR_ID_GYRO:
		imu_gyro_calibdata_write(ctrb->dev, 0, 0, 0, 0);
		hwcimu_iio_push_calib_event(indio_dev, IIO_ANGL_VEL);
		break;
	default:
		return -EINVAL;
	}
	dev_info(ctrb->dev, "calib clear success\n");
	return size;
}

static IIO_DEVICE_ATTR(in_accel_calibclear, 0200, NULL,
	hwcimu_calibclear_store, 0);

static ssize_t hwcimu_debug_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t size)
{
	int val = -1;
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	struct imu_sensor *sensor = iio_priv(indio_dev);
	struct imu_ctrb *ctrb = sensor->ctrb;

	if (sscanf(buf, "%d\n", &val) != 1) {
		dev_err(ctrb->dev, "debugon para err\n");
		return -1;
	}
	ctrb->debugon = val;
	dev_info(ctrb->dev, "debugon set %d\n", val);
	return size;
}

static IIO_DEVICE_ATTR(in_imu_debug, 0200, NULL, hwcimu_debug_store, 0);

static struct attribute *hwcimu_accel_attributes[] = {
	&iio_dev_attr_in_accel_calibrate.dev_attr.attr,
	&iio_dev_attr_in_accel_calibclear.dev_attr.attr,
	&iio_dev_attr_in_imu_debug.dev_attr.attr,
	NULL,
};

static const struct attribute_group hwcimu_accel_attribute_group = {
	.attrs = hwcimu_accel_attributes,
};

static const struct iio_info hwcimu_acc_info = {
	.attrs = &hwcimu_accel_attribute_group,
	.read_raw = hwcimu_read_raw,
	.read_avail = hwcimu_read_avail,
	.write_raw = hwcimu_write_raw,
	.write_raw_get_fmt = hwcimu_write_raw_get_fmt,
};

static IIO_DEVICE_ATTR(in_anglvel_calibrate, 0200, NULL,
	hwcimu_calibrate_store, 0);
static IIO_DEVICE_ATTR(in_anglvel_calibclear, 0200, NULL,
	hwcimu_calibclear_store, 0);

static struct attribute *hwcimu_anglvel_attributes[] = {
	&iio_dev_attr_in_anglvel_calibrate.dev_attr.attr,
	&iio_dev_attr_in_anglvel_calibclear.dev_attr.attr,
	NULL,
};

static const struct attribute_group hwcimu_anglvel_attribute_group = {
	.attrs = hwcimu_anglvel_attributes,
};

static const struct iio_info hwcimu_gryo_info = {
	.attrs = &hwcimu_anglvel_attribute_group,
	.read_raw = hwcimu_read_raw,
	.read_avail = hwcimu_read_avail,
	.write_raw = hwcimu_write_raw,
	.write_raw_get_fmt = hwcimu_write_raw_get_fmt,
};

static void hwcimu_axis_transposition(struct imu_3axis_data *rawdata, int position)
{
	struct imu_3axis_data tempdata;

	memcpy(&tempdata, rawdata, sizeof(struct imu_3axis_data));
	if (position == IMU_P_D_90) {
		rawdata->raw[0] = tempdata.raw[1];
		rawdata->raw[1] = 0 - tempdata.raw[0];
		rawdata->raw[2] = tempdata.raw[2];
	}
}

static void hwcimu_axis_print(struct imu_ctrb *ctrb, struct imu_sensor *sensor)
{
	int print_on = 0;

	if (ctrb == NULL || sensor == NULL) {
		return;
	}
	print_on = (sensor->readcnt != 0) && ((sensor->readcnt % 6000) == 0);
	print_on = (print_on) || (ctrb->debugon);
	if (print_on) {
		if (sensor->id == IMU_SENSOR_ID_ACCE) {
			dev_info(ctrb->dev, "acce read cnt=%d, raw=%d,%d,%d\n", sensor->readcnt,
				sensor->rawdata.raw[0], sensor->rawdata.raw[1], sensor->rawdata.raw[2]);
			dev_info(ctrb->dev, "acce calib offset=%d,%d,%d\n",
				sensor->offset_x, sensor->offset_y, sensor->offset_z);
		}
		if (sensor->id == IMU_SENSOR_ID_GYRO) {
			dev_info(ctrb->dev, "gyro read cnt=%d, raw=%d,%d,%d\n", sensor->readcnt,
				sensor->rawdata.raw[0], sensor->rawdata.raw[1], sensor->rawdata.raw[2]);
			dev_info(ctrb->dev, "gyro calib offset=%d,%d,%d\n",
				sensor->offset_x, sensor->offset_y, sensor->offset_z);
		}
	}
}

static void hwcimu_calibrator_process(struct imu_ctrb *ctrb, struct imu_sensor *sensor)
{
	int ret;
	int32_t x, y, z;
	struct iio_dev *indio_dev;

	if (ctrb == NULL || sensor == NULL) {
		return;
	}
	x = sensor->rawdata.raw[0];
	y = sensor->rawdata.raw[1];
	z = sensor->rawdata.raw[2];

	if (sensor->id == IMU_SENSOR_ID_ACCE) {
		ret = imu_acce_calibrator_process(ctrb->dev, x, y, z);
	} else if (sensor->id == IMU_SENSOR_ID_GYRO) {
		ret = imu_gyro_calibrator_process(ctrb->dev, x, y, z);
	} else {
		return;
	}
	indio_dev = ctrb->iio_devs[sensor->id];

	if (ret != IMU_CALIBRATOR_STATUS_FINISH) {
		return;
	}

	if (sensor->id == IMU_SENSOR_ID_ACCE) {
		imu_acce_calibrator_getresult(&(sensor->offset_x), &(sensor->offset_y), &(sensor->offset_z));
		imu_acce_calibrator_stop();
		sensor->offset_z = 2048 - sensor->offset_z;
		dev_info(ctrb->dev, "acce calibrator finish: %d,%d,%d\n",
			sensor->offset_x, sensor->offset_y, sensor->offset_z);
		sensor->calibrated = 1;
		imu_acce_calibdata_write(ctrb->dev, sensor->calibrated,
			sensor->offset_x, sensor->offset_y, sensor->offset_z);
		hwcimu_iio_push_calib_event(indio_dev, IIO_ACCEL);
	} else if (sensor->id == IMU_SENSOR_ID_GYRO) {
		imu_gyro_calibrator_getresult(&(sensor->offset_x), &(sensor->offset_y), &(sensor->offset_z));
		imu_gyro_calibrator_stop();
		dev_info(ctrb->dev, "gyro calibrator finish: %d,%d,%d\n",
			sensor->offset_x, sensor->offset_y, sensor->offset_z);
		sensor->calibrated = 1;
		imu_gyro_calibdata_write(ctrb->dev, sensor->calibrated,
			sensor->offset_x, sensor->offset_y, sensor->offset_z);
		hwcimu_iio_push_calib_event(indio_dev, IIO_ANGL_VEL);
	}
}

static int hwcimu_data_report(struct imu_ctrb *ctrb)
{
	int i, ret = 0;
	struct iio_dev *indio_dev;
	struct imu_sensor *sensor;
	struct imu_3axis_data rawdata;

	if (ctrb == NULL)
		return -1;

	for (i = 0; i < IMU_SENSOR_ID_MAX; i++) {
		indio_dev = ctrb->iio_devs[i];
		sensor = iio_priv(indio_dev);

		if (iio_buffer_enabled(indio_dev)) {
			memset(&rawdata, 0, sizeof(struct imu_3axis_data));
			sensor->readcnt++;
			switch (sensor->id) {
			case IMU_SENSOR_ID_ACCE:
				ret = ctrb->chipinfo->read_acce_raw(ctrb, &rawdata);
				break;
			case IMU_SENSOR_ID_GYRO:
				ret = ctrb->chipinfo->read_gyro_raw(ctrb, &rawdata);
				break;
			default:
				continue;
			}
			hwcimu_axis_transposition(&rawdata, ctrb->position);
			memcpy(&sensor->rawdata, &rawdata, sizeof(struct imu_3axis_data));
			iio_push_to_buffers_with_timestamp(indio_dev, &rawdata, ktime_get_boottime_ns());
			hwcimu_axis_print(ctrb, sensor);
			hwcimu_calibrator_process(ctrb, sensor);
		}
	}
	return 0;
}

static void hwcimu_work_handler(struct work_struct *work)
{
	struct imu_ctrb *ctrb;

	ctrb = (struct imu_ctrb *)container_of(work, struct imu_ctrb, pollingwork.work);
	hwcimu_data_report(ctrb);
	schedule_delayed_work(&ctrb->pollingwork, msecs_to_jiffies(IMU_POLLING_TIME_MS));
}

int hwcimu_chip_init(struct imu_ctrb *ctrb, bool use_spi)
{
	if (ctrb == NULL)
		return -1;
	return (ctrb->chipinfo->chip_init(ctrb));
}
EXPORT_SYMBOL_GPL(hwcimu_chip_init);

static int hwcimu_parse_dt_parameters(struct device *dev, struct imu_ctrb *ctrb)
{
	int position = 0;
	struct device_node *np = dev->of_node;

	ctrb->position = 0;
	if (np != NULL) {
		if (of_property_read_s32(np, "position", &position) == 0) {
			if (position < IMU_P_D_0 || position >= IMU_D_MAX) {
				goto HWCIMU_PARSE_DT_ERR;
			} else {
				ctrb->position = position;
			}
		} else {
			goto HWCIMU_PARSE_DT_ERR;
		}
	} else {
		goto HWCIMU_PARSE_DT_ERR;
	}
	dev_info(ctrb->dev, "imu position sets %d\n", ctrb->position);
	return 0;

HWCIMU_PARSE_DT_ERR:
	dev_err(ctrb->dev, "imu position sets default %d\n", ctrb->position);
	return -ENODEV;
}

int hwcimu_core_probe(struct device *dev, struct regmap *regmap, int irq, bool use_spi)
{
	int i, ret;
	struct imu_ctrb *ctrb;
	struct imu_info *info = NULL;

	ctrb = devm_kzalloc(dev, sizeof(*ctrb), GFP_KERNEL);
	if (!ctrb)
		return -ENOMEM;

	dev_set_drvdata(dev, (void *)ctrb);
	mutex_init(&ctrb->power_lock);
	ctrb->dev = dev;
	ctrb->regmap = regmap;
	ctrb->irq = irq;
	ctrb->debugon = 0;
	dev_info(ctrb->dev, "probe start\n");

	info = lsm6dsow_chip_probe(ctrb);
	if (info == NULL) {
		dev_err(ctrb->dev, "no chip probed!\n");
		return ret;
	}
	ctrb->chipinfo = info;

	ret = hwcimu_chip_init(ctrb, use_spi);
	if (ret) {
		dev_err(ctrb->dev, "chip err\n");
		return ret;
	}

	for (i = 0; i < IMU_SENSOR_ID_MAX; i++) {
		ctrb->iio_devs[i] = hwcimu_alloc_iiodev(ctrb,
			&hwcimu_acc_info, &hwcimu_gryo_info, i, ctrb->chipinfo->name);
		if (!ctrb->iio_devs[i]) {
			dev_err(ctrb->dev, "iio alloc err\n");
			return -ENOMEM;
		}
		ret = devm_iio_device_register(ctrb->dev, ctrb->iio_devs[i]);
		if (ret) {
			dev_err(ctrb->dev, "iio register err\n");
			return ret;
		}
	}

	hwcimu_parse_dt_parameters(dev, ctrb);
	INIT_DELAYED_WORK(&ctrb->pollingwork, hwcimu_work_handler);

	dev_info(ctrb->dev, "probe end\n");
	return 0;
}
EXPORT_SYMBOL_GPL(hwcimu_core_probe);

MODULE_AUTHOR("Wang Wenying");
MODULE_DESCRIPTION("hwc imu driver");
MODULE_LICENSE("GPL v2");
