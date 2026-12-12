ccflags-y += -I$(srctree)/drivers/iio/proximity/st_vl53l0x
ccflags-y += -I$(srctree)/drivers/iio/proximity/st_vl53l0x/inc
ccflags-$(IIO_ST_VL53L0X_CCI) += -DCAMERA_CCI
ccflags-$(IIO_ST_LSM6DSX_TEST) += -DSTM_TEST

obj-$(CONFIG_IIO_ST_VL53L0X) += stmvl53l0x.o
stmvl53l0x-objs := stmvl53l0x_module.o stmvl53l0x_module-i2c.o \
		   stmvl53l0x_module-cci.o src/vl53l0x_api_calibration.o \
		   src/vl53l0x_api_core.o src/vl53l0x_api_ranging.o \
		   src/vl53l0x_api_strings.o src/vl53l0x_api.o \
		   src/vl53l0x_platform.o src/vl53l0x_i2c_platform.o \
		   src/vl53l0x_port_i2c.o
