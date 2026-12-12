/* Copyright Statement:
 *
 * This software/firmware and related documentation ("MediaTek Software") are
 * protected under relevant copyright laws. The information contained herein
 * is confidential and proprietary to MediaTek Inc. and/or its licensors.
 * Without the prior written permission of MediaTek inc. and/or its licensors,
 * any reproduction, modification, use or disclosure of MediaTek Software,
 * and information contained herein, in whole or in part, shall be strictly prohibited.
 */
/* MediaTek Inc. (C) 2010. All rights reserved.
 *
 * BY OPENING THIS FILE, RECEIVER HEREBY UNEQUIVOCALLY ACKNOWLEDGES AND AGREES
 * THAT THE SOFTWARE/FIRMWARE AND ITS DOCUMENTATIONS ("MEDIATEK SOFTWARE")
 * RECEIVED FROM MEDIATEK AND/OR ITS REPRESENTATIVES ARE PROVIDED TO RECEIVER ON
 * AN "AS-IS" BASIS ONLY. MEDIATEK EXPRESSLY DISCLAIMS ANY AND ALL WARRANTIES,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE IMPLIED WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE OR NONINFRINGEMENT.
 * NEITHER DOES MEDIATEK PROVIDE ANY WARRANTY WHATSOEVER WITH RESPECT TO THE
 * SOFTWARE OF ANY THIRD PARTY WHICH MAY BE USED BY, INCORPORATED IN, OR
 * SUPPLIED WITH THE MEDIATEK SOFTWARE, AND RECEIVER AGREES TO LOOK ONLY TO SUCH
 * THIRD PARTY FOR ANY WARRANTY CLAIM RELATING THERETO. RECEIVER EXPRESSLY ACKNOWLEDGES
 * THAT IT IS RECEIVER'S SOLE RESPONSIBILITY TO OBTAIN FROM ANY THIRD PARTY ALL PROPER LICENSES
 * CONTAINED IN MEDIATEK SOFTWARE. MEDIATEK SHALL ALSO NOT BE RESPONSIBLE FOR ANY MEDIATEK
 * SOFTWARE RELEASES MADE TO RECEIVER'S SPECIFICATION OR TO CONFORM TO A PARTICULAR
 * STANDARD OR OPEN FORUM. RECEIVER'S SOLE AND EXCLUSIVE REMEDY AND MEDIATEK'S ENTIRE AND
 * CUMULATIVE LIABILITY WITH RESPECT TO THE MEDIATEK SOFTWARE RELEASED HEREUNDER WILL BE,
 * AT MEDIATEK'S OPTION, TO REVISE OR REPLACE THE MEDIATEK SOFTWARE AT ISSUE,
 * OR REFUND ANY SOFTWARE LICENSE FEES OR SERVICE CHARGE PAID BY RECEIVER TO
 * MEDIATEK FOR SUCH MEDIATEK SOFTWARE AT ISSUE.
 *
 * The following software/firmware and/or related documentation ("MediaTek Software")
 * have been modified by MediaTek Inc. All revisions are subject to any receiver's
 * applicable license agreements with MediaTek Inc.
 */

/*
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 */
/*
 * Definitions for stk3a5x proximity/ambient light sensor chip.
 */
#ifndef __STK3A5X_H__
#define __STK3A5X_H__

#include "common_define.h"
#include "stk3a5x_ver.h"

#define STK3A5X_DEV_NAME         "stk3a5x"
#define ALS_NAME                 "lightsensor-level"
#define PS_NAME                  "proximity"

#define STK_ALS_ENABLE
#define STK_PS_ENABLE

#ifdef STK_ALS_ENABLE
    #define STK_ALS_CALI
    //#define STK_ALS_SKIP
    #define STK_ALS_SW_AGC
    //#define STK_ALS_MID_FIR
#endif
#ifdef STK_PS_ENABLE
    #define STK_TUNE0
    #define STK_PS_CALI
    //#define STK_PS_MULTI_PERSIST
#endif
//#define STK_PERIOD_REFRESH

#ifdef STK_TUNE0
    #include "stk_dynamicK.h"
#endif

/* Define Register Map */
#define STK3A5X_REG_STATE                   0x00
#define STK3A5X_REG_PSCTRL                  0x01
#define STK3A5X_REG_ALSCTRL1                0x02
#define STK3A5X_REG_LEDCTRL                 0x03
#define STK3A5X_REG_INTCTRL1                0x04
#define STK3A5X_REG_WAIT                    0x05
#define STK3A5X_REG_THDH1_PS                0x06
#define STK3A5X_REG_THDH2_PS                0x07
#define STK3A5X_REG_THDL1_PS                0x08
#define STK3A5X_REG_THDL2_PS                0x09
#define STK3A5X_REG_THDH1_ALS               0x0A
#define STK3A5X_REG_THDH2_ALS               0x0B
#define STK3A5X_REG_THDL1_ALS               0x0C
#define STK3A5X_REG_THDL2_ALS               0x0D
#define STK3A5X_REG_FLAG                    0x10
#define STK3A5X_REG_DATA1_PS                0x11
#define STK3A5X_REG_DATA2_PS                0x12
#define STK3A5X_REG_DATA1_ALS               0x13
#define STK3A5X_REG_DATA2_ALS               0x14
#define STK3A5X_REG_DATA1_ALS1              0x17
#define STK3A5X_REG_DATA2_ALS1              0x18
#define STK3A5X_REG_DATA1_C                 0x1B
#define STK3A5X_REG_DATA2_C                 0x1C
#define STK3A5X_REG_DATA1_PS_OFFSET         0x1D
#define STK3A5X_REG_DATA2_PS_OFFSET         0x1E
#define STK3A5X_REG_PDT_ID                  0x3E
#define STK3A5X_REG_RSRVD                   0x3F
#define STK3A5X_REG_GAINCTRL                0x4E
#define STK3A5X_REG_SW_RESET                0x80
#define STK3A5X_REG_SW_PDCTRL               0xA1
#define STK3A5X_REG_SW_INTCTRL2             0xA5
#define STK3A5X_REG_AGCTRL                  0xDB

/* Define state reg */
#define STK3A5X_STATE_EN_CT_AUTOK_SHIFT        4
#define STK3A5X_STATE_EN_INTELL_PRST_SHIFT     3
#define STK3A5X_STATE_EN_WAIT_SHIFT            2
#define STK3A5X_STATE_EN_ALS_SHIFT             1
#define STK3A5X_STATE_EN_PS_SHIFT              0

#define STK3A5X_STATE_EN_CT_AUTOK_MASK         0x10
#define STK3A5X_STATE_EN_INTELL_PRST_MASK      0x08
#define STK3A5X_STATE_EN_IRO_MASK              0x10
#define STK3A5X_STATE_EN_WAIT_MASK             0x04
#define STK3A5X_STATE_EN_ALS_MASK              0x02
#define STK3A5X_STATE_EN_PS_MASK               0x01

/* Define PS ctrl reg */
#define STK3A5X_PS_PRS_SHIFT            6
#define STK3A5X_PS_GAIN_SHIFT           4
#define STK3A5X_PS_IT_SHIFT             0

#define STK3A5X_PS_PRS_MASK             0xC0
#define STK3A5X_PS_GAIN_MASK            0x30
#define STK3A5X_PS_IT_MASK              0x0F

/* Define ALS ctrl reg */
#define STK3A5X_ALS_PRS_SHIFT           6
#define STK3A5X_ALS_GAIN_SHIFT          4
#define STK3A5X_ALS_IT_SHIFT            0

#define STK3A5X_ALS_PRS_MASK            0xC0
#define STK3A5X_ALS_GAIN_MASK           0x30
#define STK3A5X_ALS_IT_MASK             0x0F

/* Define LED ctrl reg */
#define STK3A5X_EN_CTIR_SHIFT           0
#define STK3A5X_EN_CTIRFC_SHIFT         1
#define STK3A5X_LED_IRDR_SHIFT          6
#define STK3A5X_EN_CTIR_MASK            0x01
#define STK3A5X_EN_CTIRFC_MASK          0x02
#define STK3A5X_LED_IRDR_MASK           0xC0

/* Define interrupt reg */
#define STK3A5X_INT_CTRL_SHIFT          7
#define STK3A5X_INT_INVALID_PS_SHIFT    5
#define STK3A5X_INT_ALS_SHIFT           3
#define STK3A5X_INT_PS_SHIFT            0
#define STK3A5X_INT_CTRL_MASK           0x80
#define STK3A5X_INT_INVALID_PS_MASK     0x20
#define STK3A5X_INT_ALS_MASK            0x08
#define STK3A5X_INT_PS_MASK             0x07
#define STK3A5X_INT_ALS                 0x08
#define STK3A5X_INT_PS                  0x01

/* Define flag reg */
#define STK3A5X_FLG_ALSDR_SHIFT         7
#define STK3A5X_FLG_PSDR_SHIFT          6
#define STK3A5X_FLG_ALSINT_SHIFT        5
#define STK3A5X_FLG_PSINT_SHIFT         4
#define STK3A5X_FLG_OUI_SHIFT           2
#define STK3A5X_FLG_IR_RDY_SHIFT        1
#define STK3A5X_FLG_NF_SHIFT            0

#define STK3A5X_FLG_ALSDR_MASK          0x80
#define STK3A5X_FLG_PSDR_MASK           0x40
#define STK3A5X_FLG_ALSINT_MASK         0x20
#define STK3A5X_FLG_PSINT_MASK          0x10
#define STK3A5X_FLG_OUI_MASK            0x04
#define STK3A5X_FLG_IR_RDY_MASK         0x02
#define STK3A5X_FLG_NF_MASK             0x01

/* Define ALS CTRL-2 reg */
#define STK3A5X_ALSC_GAIN_SHIFT         0x04
#define STK3A5X_ALSC_GAIN_MASK          0x30

/* Define INT-2 reg */
#define STK3A5X_INT_ALS_DR_SHIFT        0x01
#define STK3A5X_INT_PS_DR_SHIFT         0x00
#define STK3A5X_INT_ALS_DR_MASK         0x02
#define STK3A5X_INT_PS_DR_MASK          0x01

/* Define ALS/PS parameters */
#define STK3A5X_PS_PRS1                0x00
#define STK3A5X_PS_PRS2                0x40
#define STK3A5X_PS_PRS4                0x80
#define STK3A5X_PS_PRS16               0xC0

#define STK3A5X_PS_GAIN1               0x00
#define STK3A5X_PS_GAIN2               0x10
#define STK3A5X_PS_GAIN4               0x20
#define STK3A5X_PS_GAIN8               0x30
#define STK3A5X_PS_GAIN16              0x01

#define STK3A5X_PS_IT100               0x00
#define STK3A5X_PS_IT200               0x01
#define STK3A5X_PS_IT400               0x02
#define STK3A5X_PS_IT800               0x03

#define STK3A5X_ALS_PRS1               0x00
#define STK3A5X_ALS_PRS2               0x40
#define STK3A5X_ALS_PRS4               0x80
#define STK3A5X_ALS_PRS8               0xC0

#define STK3A5X_ALS_GAIN1              0x00
#define STK3A5X_ALS_GAIN4              0x10
#define STK3A5X_ALS_GAIN16             0x20
#define STK3A5X_ALS_GAIN64             0x30
#define STK3A5X_ALS_GAIN128            0x02

#define STK3A5X_ALS_IT25               0x00
#define STK3A5X_ALS_IT50               0x01
#define STK3A5X_ALS_IT100              0x02
#define STK3A5X_ALS_IT200              0x03

#define STK3A5X_ALSC_GAIN1             0x00
#define STK3A5X_ALSC_GAIN4             0x10
#define STK3A5X_ALSC_GAIN16            0x20
#define STK3A5X_ALSC_GAIN64            0x30
#define STK3A5X_ALSC_GAIN128           0x04

#define STK3A5X_ALS_A_GAIN4            0x00
#define STK3A5X_ALS_A_GAIN2            0x04
#define STK3A5X_ALS_A_GAIN1            0x08

#define STK3A5X_ALSC_A_GAIN4           0x00
#define STK3A5X_ALSC_A_GAIN2           0x10
#define STK3A5X_ALSC_A_GAIN1           0x20

#define STK3A5X_LED_3_125mA            0x00
#define STK3A5X_LED_6_25mA             0x10
#define STK3A5X_LED_12_5mA             0x20
#define STK3A5X_LED_25mA               0x30
#define STK3A5X_LED_50mA               0x40
#define STK3A5X_LED_100mA              0x60
#define STK3A5X_LED_150mA              0x80

#define STK3A5X_WAIT20                 0x0C
#define STK3A5X_WAIT50                 0x20
#define STK3A5X_WAIT100                0x40

#define STK3A5X_INTELL_20              0x32
#define STK3A5X_BGIR_PS_INVALID        0x28
#define STK_PS_CALI_DATA_NUM           3
#define STK3A5X_PS_BGIR_THRESHOLD      0x64

#define STK3A5X_DEFAULT_CT             6000
#define STK3A5X_LT_N_CT                1700
#define STK3A5X_HT_N_CT                2200
#define STK3A5X_PS_BOOT_THD_RATIO      2

#ifdef STK_ALS_SW_AGC
    #define STK3A5X_SW_AGC_ALS_IT_HTD   30000
    #define STK3A5X_SW_AGC_ALS_IT_LTD   500
#endif

#ifdef STK_TUNE0
    #define STK3A5X_TUNE0_TIME          100//ms
#endif  /* #ifdef STK_TUNE0 */

#define STK3A5X_ALS_THRESHOLD           10
#define STK3A5X_ALS_CALI_TARGET_LUX     500
#define STK3A5X_PS_CALI_TIMES           5
#define STK3A5X_PS_CALI_MAX_CROSSTALK   3000
#define STK3A5X_PS_CALI_DIFF            40

typedef enum
{
    STK3A5X_NONE        = 0x0,
    STK3A5X_ALS         = 0x1,
    STK3A5X_PS          = 0x2,
    STK3A5X_ALL         = 0x4,
} stk3a5x_sensor_type;

typedef enum
{
#ifdef STK_TUNE0
    STK3A5X_TUNE0_TIMER,
#endif
    STK3A5X_DATA_TIMER_ALPS,
    STK3A5X_BOOT_REPORT_TIMER_PS,
#ifdef STK_ALS_SKIP
    STK3A5X_SKIP_TIMER_ALS,
#endif
} stk3a5x_timer_type;

typedef enum
{
    STK3A5X_CALI_TIMER_ALS,
    STK3A5X_CALI_TIMER_PS,
} stk3a5x_cali_timer_type;

typedef struct stk3a5x_register_table
{
    uint8_t address;
    uint8_t value;
    uint8_t mask_bit;
} stk3a5x_register_table;

typedef enum
{
    STK3A5X_PRX_NEAR_BY = 0,
    STK3A5X_PRX_FAR_AWAY = 1,
    STK3A5X_PRX_NEAR_BY_UNKNOWN = -1,
} stk3a5x_prx_nearby_type;

#if (defined(STK_ALS_CALI) | defined(STK_PS_CALI))
typedef enum
{
    STK3A5X_CALI_IDLE,
    STK3A5X_CALI_RUNNING,
    STK3A5X_CALI_FAILED,
    STK3A5X_CALI_DONE
} stk3a5x_calibration_status;
#endif

typedef struct stk3a5x_cali_table
{
    uint32_t als_version;
    uint32_t ps_version;
    uint32_t als_scale;
    uint32_t als_bias;
    uint32_t ps_near_thd;
    uint32_t ps_far_thd;
    uint32_t ps_ctir;
} stk3a5x_cali_table;

typedef struct stk3a5x_cali_info
{
#if (defined(STK_ALS_CALI) | defined(STK_PS_CALI))
    stk3a5x_cali_timer_type     cali_sensor;
    stk3a5x_calibration_status  cali_status;
#endif
    stk3a5x_cali_table          cali_para;
} stk3a5x_cali_info;

typedef enum
{
    STK3A5X_ALS_DX1 = 1,
    STK3A5X_ALS_DX4 = 4,
    STK3A5X_ALS_DX16 = 16,
    STK3A5X_ALS_DX64 = 64,
    STK3A5X_ALS_DX128 = 128,
} stk3a5x_als_dgain;

typedef enum
{
    STK3A5X_ALS_AX4 = 4,
    STK3A5X_ALS_AX2 = 2,
    STK3A5X_ALS_AX1 = 1,
} stk3a5x_als_again;

/* platform data */
struct stk3a5x_platform_data
{
    uint32_t    als_scale;
    bool        als_is_dri;
    uint16_t    ps_thd_near;
    uint16_t    ps_thd_far;
    bool        ps_is_dri;
    int         int_pin;
    uint32_t    int_flags;
};

typedef struct stk3a5x_ps_info
{
    bool                        first_init;
    bool                        cali_enable;
    bool                        enable;
    uint16_t                    thd_near;
    uint16_t                    thd_far;
    uint16_t                    fac_ct;
    stk3a5x_prx_nearby_type     last_nearby;
    uint16_t                    last_raw_data;
    uint8_t                     ps_ctrl_reg;
    bool                        is_dri;
#ifdef STK_TUNE0
    stk_tune0_info              tune0_info;
#endif
    bool                        ps_report;
    bool                        is_bgir_valid;
    uint8_t                     cali_failed_count;
    uint16_t                    ps_cali_data[STK_PS_CALI_DATA_NUM];
    uint32_t                    ps_cali_data_avg;
    uint8_t                     ps_cali_loop;
    int                         fac_cali;
} stk3a5x_ps_info;

typedef struct stk3a5x_als_info
{
    bool                        first_init;
    bool                        cali_enable;
    bool                        enable;
    uint8_t                     als_ctrl_reg;
    uint32_t                    scale;
    bool                        is_dri;
    uint16_t                    als_threshold_high;
    uint16_t                    als_threshold_low;
#ifdef STK_ALS_MID_FIR
    stk3a5x_data_filter         als_data_filter;
#endif
    uint8_t                     cali_failed_count;
    uint16_t                    last_raw_data[5];
    uint16_t                    origine_data[5];
    uint16_t                    als_cali_data;
    int                         last_lux;
    bool                        als_skip;
    stk3a5x_als_again           als_cur_again;
    stk3a5x_als_dgain           als_cur_dgain;
} stk3a5x_als_info;

typedef struct stk3a5x_data stk3a5x_data;
typedef void (*STK_REPORT_CB)(stk3a5x_data *, int);

struct stk3a5x_data
{
    struct stk3a5x_platform_data    *pdata;
    const struct stk_bus_ops        *bops;
    const struct stk_timer_ops      *tops;
    const struct stk_gpio_ops       *gops;
    int                     bus_idx;
    STK_REPORT_CB           als_report_cb;
    STK_REPORT_CB           ps_report_cb;
    uint8_t pid;
    stk_gpio_info               gpio_info;
#ifdef STK_TUNE0
    stk_timer_info              tune0_timer_info;
#endif
#ifdef STK_ALS_SKIP
    stk_timer_info              als_skip_timer_info;
#endif
#if (defined(STK_ALS_CALI) || defined(STK_PS_CALI))
    stk_timer_info              cali_timer_info;
#endif
    stk3a5x_cali_info       cali_info;
    stk3a5x_ps_info         ps_info;
    stk3a5x_als_info        als_info;
    stk_timer_info          alps_timer_info;
    bool                    first_init;
    uint16_t                dbg_cnt;
};

/**
 * @brief reset ic and wait 15ms, check ic pid, and initial all default register.
 *
 * @param alps_data driver als&ps struct
 * @return int 0 is successful, others is fail.
 */
int32_t stk3a5x_init_client(struct stk3a5x_data *alps_data);

/**
 * @brief enable sensor function by set sensor_type, that will register timer & irq function.
 *
 * @param alps_data
 * @param sensor_type select sensor type to enable
 * @param en set true to enable, false to disable
 * @return int32_t 0 is successful, others is fail.
 */
int32_t stk3a5x_alps_set_config(struct stk3a5x_data *alps_data, stk3a5x_sensor_type sensor_type, bool en);

/**
 * @brief clear flag register
 *
 * @param alps_data
 * @param org_flag_reg current flag value
 * @param clr clear mask
 * @return int32_t
 */
int32_t stk3a5x_clr_flag(struct stk3a5x_data *alps_data, uint8_t org_flag_reg, uint8_t clr);

/**
 * @brief process data when timer trigger
 *
 * @param alpsdata should input als&ps driver struct
 */
void stk3a5x_get_data_polling(void *alpsdata);

/**
 * @brief process data when gpio irq trigger
 *
 * @param alpsdata should input als&ps driver struct
 */
void stk3a5x_get_data_dri(void *alpsdata);

/**
 * @brief dump current register valu
 *
 * @param alps_data
 */
void stk3a5x_dump_reg(struct stk3a5x_data *alps_data);

/**
 * @brief get default register value
 *
 * @param reg input register
 * @param value return value
 */
void stk3a5x_get_reg_default_setting(uint8_t reg, uint16_t* value);

/**
 * @brief get registry table
 *
 * @param alps_data
 * @return int32_t 0 is successful, others is fail.
 */
int32_t stk3a5x_request_registry(struct stk3a5x_data *alps_data);

/**
 * @brief save registry table
 *
 * @param alps_data
 * @return int32_t 0 is successful, others is fail.
 */
int32_t stk3a5x_update_registry(struct stk3a5x_data *alps_data);

#ifdef STK_ALS_ENABLE
    /**
     * @brief get current als date
     *
     * @param alps_data
     * @return int32_t 0 is successful, others is fail.
     */

    int32_t stk3a5x_als_get_data(struct stk3a5x_data *alps_data);

    /**
     * @brief set als threshold
     *
     * @param alps_data
     * @param thd_h als high threshold
     * @param thd_l als low threshold
     * @return int32_t
     */
    int32_t stk3a5x_als_set_thd(struct stk3a5x_data *alps_data, uint16_t thd_h, uint16_t thd_l);
#ifdef STK_ALS_SKIP
    /**
     * @brief skip one als data
     *
     * @param alpsdata
     */
    void stk3a5x_als_skip_task(void *alpsdata);
#endif
#endif

#ifdef STK_PS_ENABLE
    /**
     * @brief get current ps date
     *
     * @param alps_data
     * @param flag current flag value
     * @return int32_t 0 is successful, others is fail.
     */
    int32_t stk3a5x_ps_get_data(struct stk3a5x_data *alps_data, uint8_t flag);

    /**
     * @brief get current ps data without notify function
     *
     * @param alps_data
     * @param raw_data return current ps raw data
     * @return int32_t 0 is successful, others is fail.
     */
    int32_t stk3a5x_ps_get_data_without_notify(struct stk3a5x_data *alps_data, uint16_t *raw_data);

    /**
     * @brief set ps threshold
     *
     * @param alps_data
     * @param thd_h near threshold
     * @param thd_l far threshold
     * @return int32_t 0 is successful, others is fail.
     */
    int32_t stk3a5x_ps_set_thd(struct stk3a5x_data *alps_data, uint16_t thd_h, uint16_t thd_l);
#ifdef STK_TUNE0
    /**
     * @brief process ps tune0 when timer trigger
     *
     * @param alpsdata
     */
    void stk3a5x_ps_dynamicK_tracking_task(void *alpsdata);
#endif
#endif

#if (defined(STK_ALS_CALI)|| defined(STK_PS_CALI))
    /**
     * @brief als calibration
     *
     * @param alps_data
     * @return int32_t 0 is successful, others is fail.
     */
    int32_t stk3a5x_cali_als(struct stk3a5x_data *alps_data);

    /**
     * @brief ps calibration
     *
     * @param alps_data
     * @return int32_t 0 is successful, others is fail.
     */
    int32_t stk3a5x_cali_ps(struct stk3a5x_data *alps_data);
#endif

#define STK3A5X_ALS_REPORT(stk_data, data)                      if ((stk_data)->als_report_cb)      ((stk_data)->als_report_cb(stk_data, data))
#define STK3A5X_PS_REPORT(stk_data, data)                       if ((stk_data)->ps_report_cb)       ((stk_data)->ps_report_cb(stk_data, data))

#endif