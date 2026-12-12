#ifndef __HWCIMU_CORE_H
#define __HWCIMU_CORE_H

#include "../imu.h"

int hwcimu_chip_init(struct imu_ctrb *ctrb, bool use_spi);
int hwcimu_core_probe(struct device *dev, struct regmap *regmap, int irq, bool use_spi);
#endif
