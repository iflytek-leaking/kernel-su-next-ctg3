/**
 * @file stk3a5x_ver.h
 *
 * Copyright (c) 2020, Sensortek.
 * All rights reserved.
 *
 ******************************************************************************/

/*==============================================================================

    Change Log:

    EDIT HISTORY FOR FILE

    Feb 17 2022 STK - 2.1.1
      - Pass sensor execution environment validation tool all items
    JUN  2 2023 STK - 2.2.0
      - change strcpy and print args and fixing abs define
    JUN 14 2023 STK - 2.3.0
      - edit print function and remove print define
    JUL 20 2023 STK - 2.4.0
      - Remove stk_als_max_min & stk_als_check_code
    Aug  8 2023 STK - 2.5.0
      - Move Common define to common_define.h
      - change TUNE0 to stkdynamicK
    Jan  9 2024 STK - 2.6.0
      - check function return type
      - change callback argument
      - add public function annotation in header file
  ============================================================================*/

#ifndef _STK3A5X_VER_H
#define _STK3A5X_VER_H

// 32-bit version number represented as major[31:16].minor[15:8].rev[7:0]
#define STK3A5X_MAJOR        2
#define STK3A5X_MINOR        6
#define STK3A5X_REV          0
#define VERSION_STK3A5X  ((STK3A5X_MAJOR<<16) | (STK3A5X_MINOR<<8) | STK3A5X_REV)

#endif //_STK3A5X_VER_H

