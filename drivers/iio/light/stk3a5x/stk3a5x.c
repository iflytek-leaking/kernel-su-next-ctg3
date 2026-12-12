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

/* stk3a5x.c - stk3a5x proximity/ambient light (driver)
 *
 * Author: Bokai Wang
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
#include "stk3a5x.h"

/******************************************************************************
 * configuration
*******************************************************************************/
#ifdef STK_ALS_MID_FIR
    static void stk3a5x_als_bubble_sort(uint16_t* sort_array, uint8_t size_n);
#endif // STK_ALS_MID_FIR

/****************************************************************************************************
* Declaration Initiation Setting
****************************************************************************************************/
stk3a5x_register_table stk3a5x_default_register_table[] =
{
#ifdef STK_PS_MULTI_PERSIST
    {STK3A5X_REG_PSCTRL,            (STK3A5X_PS_PRS4 | STK3A5X_PS_IT400),                           0xFF},
#else
    {STK3A5X_REG_PSCTRL,            (STK3A5X_PS_PRS1 | STK3A5X_PS_IT400),                           0xFF},
#endif
    {STK3A5X_REG_ALSCTRL1,          (STK3A5X_ALS_PRS1 | STK3A5X_ALS_IT100),                         0xFF},
    {STK3A5X_REG_LEDCTRL,           STK3A5X_LED_25mA,                                               0xFF},
    {STK3A5X_REG_WAIT,              STK3A5X_WAIT100,                                                0xFF},
    {STK3A5X_REG_GAINCTRL,          STK3A5X_ALS_GAIN128 | STK3A5X_ALSC_GAIN128 | STK3A5X_PS_GAIN16, 0xFF},
    {0xDB,                          0x15,                                                           0xFF},
#ifdef STK_PERIOD_REFRESH
    {0x4F,                          STK3A5X_INTELL_20,                                              0xFF},
#endif
    {0xA0,                          0x10,                                                           0x10},
    {0xAA,                          STK3A5X_PS_BGIR_THRESHOLD,                                      0x7F},
#ifdef CONFIG_STK_ALS_DRI
    {0xF1,                          0x02,                                                           0x02}
#endif
    {0xF6,                          0x82,                                                           0x82},
    {0x81,                          0x03,                                                           0xFF},
};

stk3a5x_register_table stk3a5x_default_als_thd_table[] =
{
    {STK3A5X_REG_THDH1_ALS, 0x00, 0xFF},
    {STK3A5X_REG_THDH2_ALS, 0x00, 0xFF},
    {STK3A5X_REG_THDL1_ALS, 0xFF, 0xFF},
    {STK3A5X_REG_THDL2_ALS, 0xFF, 0xFF},
};

stk3a5x_register_table stk3a5x_default_ps_thd_table[] =
{
    {STK3A5X_REG_THDH1_PS,  0x00, 0xFF},
    {STK3A5X_REG_THDH2_PS,  0x00, 0xFF},
    {STK3A5X_REG_THDL1_PS,  0xFF, 0xFF},
    {STK3A5X_REG_THDL2_PS,  0xFF, 0xFF},
};

stk3a5x_register_table stk3a5x_default_otp_table[] =
{
    {0x93,  0x01,   0x01},
    {0x90,  0x11,   0x3f},
    {0x92,  0x01,   0x02},
    {0x93,  0x00,   0x01},
};

uint8_t stk3a5x_pid_list[] = {0x51, 0x52, 0x53, 0x54, 0x56, 0x57};

void stk3a5x_dump_reg(struct stk3a5x_data *alps_data)
{
    uint8_t stk3a5x_reg_map[] =
    {
        STK3A5X_REG_STATE,
        STK3A5X_REG_PSCTRL,
        STK3A5X_REG_ALSCTRL1,
        STK3A5X_REG_LEDCTRL,
        STK3A5X_REG_INTCTRL1,
        STK3A5X_REG_WAIT,
        STK3A5X_REG_THDH1_PS,
        STK3A5X_REG_THDH2_PS,
        STK3A5X_REG_THDL1_PS,
        STK3A5X_REG_THDL2_PS,
        STK3A5X_REG_THDH1_ALS,
        STK3A5X_REG_THDH2_ALS,
        STK3A5X_REG_THDL1_ALS,
        STK3A5X_REG_THDL2_ALS,
        STK3A5X_REG_FLAG,
        STK3A5X_REG_DATA1_PS,
        STK3A5X_REG_DATA2_PS,
        STK3A5X_REG_DATA1_ALS,
        STK3A5X_REG_DATA2_ALS,
        STK3A5X_REG_DATA1_C,
        STK3A5X_REG_DATA2_C,
        STK3A5X_REG_DATA1_PS_OFFSET,
        STK3A5X_REG_DATA2_PS_OFFSET,
        STK3A5X_REG_PDT_ID,
        STK3A5X_REG_RSRVD,
        STK3A5X_REG_GAINCTRL,
        0x4F,
        0xFA,
    };
    uint8_t i = 0;
    uint16_t n = sizeof(stk3a5x_reg_map) / sizeof(stk3a5x_reg_map[0]);
    uint8_t reg_data;
    int err = 0;

    if(alps_data->dbg_cnt > 10000){
        alps_data->dbg_cnt = 0;
    }

    i = alps_data->dbg_cnt % n;

    err = STK_REG_READ(alps_data, stk3a5x_reg_map[i], &reg_data);

    if(err < 0)
    {
        STK_ERR("fail, ret=%d", err);
        return;
    }
    else
    {
        STK_ERR("Reg[0x%X] = 0x%X", stk3a5x_reg_map[i], reg_data);
    }


    if(i == 0){
        STK_ERR("version=20240510");
    }

    alps_data->dbg_cnt++;
}
/****************************************************************************************************
* System Setting
****************************************************************************************************/
int32_t stk3a5x_request_registry(struct stk3a5x_data *alps_data)
{
    int32_t err = 0;

    STK_ERR("Load Calibration Parameter");
    // User Add Load Calibration Parameter Function

    STK_ERR("als_version = 0x%X, als_scale = 0x%X",
            alps_data->cali_info.cali_para.als_version,
            alps_data->cali_info.cali_para.als_scale);
    STK_ERR("ps_version = 0x%X, ps_near = 0x%X, ps_far = 0x%X, ps_ctir = 0x%X",
            alps_data->cali_info.cali_para.ps_version,
            alps_data->cali_info.cali_para.ps_near_thd,
            alps_data->cali_info.cali_para.ps_far_thd,
            alps_data->cali_info.cali_para.ps_ctir);

    return err;
}

int32_t stk3a5x_update_registry(struct stk3a5x_data *alps_data)
{
    int32_t err = 0;

    STK_ERR("Save Calibration Parameter");
    // User Add Save Calibration Parameter Function
    // Data Pointer &alps_data->cali_info.cali_para
    // Data Size sizeof(stk3a5x_cali_table)

    return err;
}

void stk3a5x_get_reg_default_setting(uint8_t reg, uint16_t* value)
{
    uint16_t reg_count = 0, reg_num = sizeof(stk3a5x_default_register_table) / sizeof(stk3a5x_register_table);

    for (reg_count = 0; reg_count < reg_num; reg_count++)
    {
        if (stk3a5x_default_register_table[reg_count].address == reg)
        {
            *value = (uint16_t)stk3a5x_default_register_table[reg_count].value;
            return;
        }
    }

    *value = 0x7FFF;
}

static void stk3a5x_start_timer(struct stk3a5x_data *alps_data, stk3a5x_timer_type timer_type)
{
    switch (timer_type)
    {
#ifdef STK_TUNE0

        case STK3A5X_TUNE0_TIMER:
            STK_TIMER_START(alps_data, &alps_data->tune0_timer_info);
            break;
#endif

        case STK3A5X_DATA_TIMER_ALPS:
            STK_TIMER_START(alps_data, &alps_data->alps_timer_info);
            break;
#ifdef STK_ALS_SKIP

        case STK3A5X_SKIP_TIMER_ALS:
            STK_TIMER_START(alps_data, &alps_data->als_skip_timer_info);
            break;
#endif

        case STK3A5X_BOOT_REPORT_TIMER_PS:
            break;
    }
}

static void stk3a5x_stop_timer(struct stk3a5x_data *alps_data, stk3a5x_timer_type timer_type)
{
    switch (timer_type)
    {
#ifdef STK_TUNE0

        case STK3A5X_TUNE0_TIMER:
            STK_TIMER_STOP(alps_data, &alps_data->tune0_timer_info);
            break;
#endif

        case STK3A5X_DATA_TIMER_ALPS:
            STK_TIMER_STOP(alps_data, &alps_data->alps_timer_info);
            break;
#ifdef STK_ALS_SKIP

        case STK3A5X_SKIP_TIMER_ALS:
            STK_TIMER_STOP(alps_data, &alps_data->als_skip_timer_info);
            break;
#endif

        case STK3A5X_BOOT_REPORT_TIMER_PS:
            break;
    }
}

static int32_t stk3a5x_register_timer(struct stk3a5x_data *alps_data, stk3a5x_timer_type timer_type)
{
    switch (timer_type)
    {
#ifdef STK_TUNE0

        case STK3A5X_TUNE0_TIMER:
            strcpy(alps_data->tune0_timer_info.wq_name, "stk_ps_tune0_wq");
            alps_data->tune0_timer_info.timer_unit = M_SECOND;
            alps_data->tune0_timer_info.interval_time = STK3A5X_TUNE0_TIME;
            alps_data->tune0_timer_info.timer_cb = stk3a5x_ps_dynamicK_tracking_task;
            alps_data->tune0_timer_info.is_active = false;
            alps_data->tune0_timer_info.is_exist = false;
            alps_data->tune0_timer_info.user_data = alps_data;
            STK_TIMER_REGISTER(alps_data, &alps_data->tune0_timer_info);
            break;
#endif

        case STK3A5X_DATA_TIMER_ALPS:
            strcpy(alps_data->alps_timer_info.wq_name, "stk_alps_wq");
            alps_data->alps_timer_info.timer_unit = M_SECOND;
            alps_data->alps_timer_info.interval_time = 105;
            alps_data->alps_timer_info.timer_cb = stk3a5x_get_data_polling;
            alps_data->alps_timer_info.is_active = false;
            alps_data->alps_timer_info.is_exist = false;
            alps_data->alps_timer_info.user_data = alps_data;
            STK_TIMER_REGISTER(alps_data, &alps_data->alps_timer_info);
            break;
#ifdef STK_ALS_SKIP

        case STK3A5X_SKIP_TIMER_ALS:
            strcpy(alps_data->als_skip_timer_info.wq_name, "stk_als skip_wq");
            alps_data->als_skip_timer_info.timer_unit = M_SECOND;
            alps_data->als_skip_timer_info.interval_time = 105;
            alps_data->als_skip_timer_info.timer_cb = stk3a5x_als_skip_task;
            alps_data->als_skip_timer_info.is_active = false;
            alps_data->als_skip_timer_info.is_exist = false;
            alps_data->als_skip_timer_info.user_data = alps_data;
            STK_TIMER_REGISTER(alps_data, &alps_data->als_skip_timer_info);
            break;
#endif

        case STK3A5X_BOOT_REPORT_TIMER_PS:
            break;
    }

    return 0;
}

static int stk3a5x_register_interrupt(struct stk3a5x_data *alps_data)
{
    int err = 0;
    strcpy(alps_data->gpio_info.wq_name, "stk_irq_wq");
    strcpy(alps_data->gpio_info.device_name, "ALS-eint");
    alps_data->gpio_info.gpio_cb = stk3a5x_get_data_dri;
    alps_data->gpio_info.trig_type = TRIGGER_LOW;
    alps_data->gpio_info.is_active = false;
    alps_data->gpio_info.is_exist = false;
    alps_data->gpio_info.user_data = alps_data;
    err = STK_GPIO_IRQ_REGISTER(alps_data, &alps_data->gpio_info);

    if (err != 0)
    {
        return err;
    }

    return 0;
}

static uint8_t stk3a5x_get_mid(struct stk3a5x_data *alps_data)
{
    int32_t err;
    uint8_t val = 0;
    err = STK_REG_READ(alps_data, 0xE0, &val);

    if (err < 0)
    {
        STK_ERR("fail, ret=%d", err);
        return err;
    }

    return val;
}

static int32_t stk3a5x_prst_cnt_rst_sel(struct stk3a5x_data *alps_data)
{
    uint8_t reg_value = 0x0;
    int32_t err = 0;

    if (0 == (stk3a5x_get_mid(alps_data) & 0x1))
    {
        reg_value = 0x1;
    }

    err = STK_REG_READ_MODIFY_WRITE(alps_data, 0xFA, reg_value, 0xFF);

    if (err < 0)
    {
        STK_ERR("write i2c error");
        return err;
    }

    return err;
}

static int32_t stk3a5x_init_all_reg(struct stk3a5x_data *alps_data, bool default_gain)
{
    int32_t ret = 0;
    uint16_t reg_count = 0, reg_num = sizeof(stk3a5x_default_register_table) / sizeof(stk3a5x_register_table);

    for (reg_count = 0; reg_count < reg_num; reg_count++)
    {
        if (default_gain == false)
        {
            if (stk3a5x_default_register_table[reg_count].address == STK3A5X_REG_GAINCTRL)
            {
                ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                                stk3a5x_default_register_table[reg_count].address,
                                                stk3a5x_default_register_table[reg_count].value & 0x01,
                                                stk3a5x_default_register_table[reg_count].mask_bit);

                if (ret < 0)
                {
                    STK_ERR("write i2c error");
                    return ret;
                }

                continue;
            }
            else if (stk3a5x_default_register_table[reg_count].address == STK3A5X_REG_ALSCTRL1)
            {
                ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                                stk3a5x_default_register_table[reg_count].address,
                                                stk3a5x_default_register_table[reg_count].value & 0xCF,
                                                stk3a5x_default_register_table[reg_count].mask_bit);

                if (ret < 0)
                {
                    STK_ERR("write i2c error");
                    return ret;
                }

                continue;
            }
        }

        ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                        stk3a5x_default_register_table[reg_count].address,
                                        stk3a5x_default_register_table[reg_count].value,
                                        stk3a5x_default_register_table[reg_count].mask_bit);

        if (ret < 0)
        {
            STK_ERR("write i2c error");
            return ret;
        }
    }

    ret = stk3a5x_prst_cnt_rst_sel(alps_data);
    return ret;
}

int32_t stk3a5x_clr_flag(struct stk3a5x_data *alps_data, uint8_t org_flag_reg, uint8_t clr)
{
    uint8_t w_flag;
    int32_t ret;
    w_flag = org_flag_reg | (STK3A5X_FLG_ALSINT_MASK | STK3A5X_FLG_PSINT_MASK);
    w_flag &= (~clr);
    ret = STK_REG_WRITE(alps_data, STK3A5X_REG_FLAG, w_flag);

    if (ret < 0)
        STK_ERR("fail, ret=%d", ret);

    return ret;
}

#ifdef STK_ALS_ENABLE
static int stk3a5x_als_set_gain(struct stk3a5x_data *alps_data, bool again_sel, stk3a5x_als_again again, bool dgain_sel, stk3a5x_als_dgain dgain)
{
    int ret = 0;
    uint8_t temp1_reg, temp2_reg;

    if (again_sel)
    {
        STK_LOG("again = 0x%x", again);
        ret = STK_REG_READ(alps_data, STK3A5X_REG_AGCTRL, &temp1_reg);

        if (ret < 0)
        {
            STK_ERR("i2c transfer error");
            return ret;
        }

        switch (again)
        {
            case STK3A5X_ALS_AX1:
                temp1_reg |= (STK3A5X_ALSC_A_GAIN2 | (STK3A5X_ALSC_A_GAIN2 >> 2));
                break;

            case STK3A5X_ALS_AX2:
                temp1_reg |= (STK3A5X_ALSC_A_GAIN1 | (STK3A5X_ALSC_A_GAIN1 >> 2));
                break;

            default: //STK3A5X_ALSC_A_GAIN4
                break;
        }

        ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                        STK3A5X_REG_AGCTRL,
                                        temp1_reg,
                                        0xFF);

        if (ret < 0)
        {
            STK_ERR("i2c transfer error");
            return ret;
        }

        alps_data->als_info.als_cur_again = again;
    }

    if (dgain_sel)
    {
        STK_LOG("dgain = %d", dgain);
        ret = STK_REG_READ(alps_data, STK3A5X_REG_GAINCTRL, &temp1_reg);

        if (ret < 0)
        {
            STK_ERR("i2c transfer error");
            return ret;
        }

        ret = STK_REG_READ(alps_data, STK3A5X_REG_ALSCTRL1, &temp2_reg);

        if (ret < 0)
        {
            STK_ERR("i2c transfer error");
            return ret;
        }

        temp1_reg &= 0x01;
        temp2_reg &= 0xCF;

        switch (dgain)
        {
            case STK3A5X_ALS_DX64:
                temp1_reg |= STK3A5X_ALSC_GAIN64;
                temp2_reg |= STK3A5X_ALS_GAIN64;
                break;

            case STK3A5X_ALS_DX16:
                temp1_reg |= STK3A5X_ALSC_GAIN16;
                temp2_reg |= STK3A5X_ALS_GAIN16;
                break;

            case STK3A5X_ALS_DX4:
                temp1_reg |= STK3A5X_ALSC_GAIN4;
                temp2_reg |= STK3A5X_ALS_GAIN4;
                break;

            default: //STK3A5X_ALS_DX1 or STK3A5X_ALS_DX128
                break;
        }

        if (dgain == STK3A5X_ALS_DX128)
        {
            temp1_reg |= (STK3A5X_ALSC_GAIN128 | STK3A5X_ALS_GAIN128);
        }

        ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                        STK3A5X_REG_ALSCTRL1,
                                        temp2_reg,
                                        0xFF);

        if (ret < 0)
        {
            STK_ERR("i2c transfer error");
            return ret;
        }

        ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                        STK3A5X_REG_GAINCTRL,
                                        temp1_reg,
                                        0xFF);

        if (ret < 0)
        {
            STK_ERR("i2c transfer error");
            return ret;
        }

        alps_data->als_info.als_cur_dgain = dgain;
        STK_LOG("als_cur_dgain = %d", alps_data->als_info.als_cur_dgain);
    }

    return ret;
}

static int stk3a5x_als_get_gain(struct stk3a5x_data *alps_data)
{
    int ret = 0;
    uint8_t temp_reg;
    ret = STK_REG_READ(alps_data, STK3A5X_REG_AGCTRL, &temp_reg);

    if (ret < 0)
    {
        STK_ERR("i2c transfer error");
        return ret;
    }

    switch (temp_reg & 0x30)
    {
        case STK3A5X_ALS_A_GAIN1:
            alps_data->als_info.als_cur_again = STK3A5X_ALS_AX1;
            break;

        case STK3A5X_ALS_A_GAIN2:
            alps_data->als_info.als_cur_again = STK3A5X_ALS_AX2;
            break;

        default: //STK3A5X_ALS_A_GAIN4
            alps_data->als_info.als_cur_again = STK3A5X_ALS_AX4;
            break;
    }

    ret = STK_REG_READ(alps_data, STK3A5X_REG_GAINCTRL, &temp_reg);

    if (ret < 0)
    {
        STK_ERR("i2c transfer error");
        return ret;
    }

    if (temp_reg & STK3A5X_ALSC_GAIN128)
    {
        alps_data->als_info.als_cur_dgain = STK3A5X_ALS_DX128;
    }
    else
    {
        ret = STK_REG_READ(alps_data, STK3A5X_REG_ALSCTRL1, &temp_reg);

        if (ret < 0)
        {
            STK_ERR("i2c transfer error");
            return ret;
        }

        switch (temp_reg & 0x30)
        {
            case STK3A5X_ALS_GAIN64:
                alps_data->als_info.als_cur_dgain = STK3A5X_ALS_DX64;
                break;

            case STK3A5X_ALS_GAIN16:
                alps_data->als_info.als_cur_dgain = STK3A5X_ALS_DX16;
                break;

            case STK3A5X_ALS_GAIN4:
                alps_data->als_info.als_cur_dgain = STK3A5X_ALS_DX4;
                break;

            default: //STK3A5X_ALS_GAIN1
                alps_data->als_info.als_cur_dgain = STK3A5X_ALS_DX1;
                break;
        }
    }

    STK_LOG("again = 0x%x, dgain = %d", alps_data->als_info.als_cur_again, alps_data->als_info.als_cur_dgain);
    return ret;
}

#ifdef STK_ALS_SW_AGC
static int stk3a5x_als_gain_control_L(struct stk3a5x_data *alps_data)
{
    int ret = 0;
    uint16_t adjust_dgain = alps_data->als_info.als_cur_dgain;

    STK_LOG("ALS = %d, C = %d", alps_data->als_info.last_raw_data[0], alps_data->als_info.last_raw_data[4]);

    if (((alps_data->als_info.last_raw_data[0] > STK3A5X_SW_AGC_ALS_IT_HTD) ||
         (alps_data->als_info.last_raw_data[4] > STK3A5X_SW_AGC_ALS_IT_HTD)) &&
        (alps_data->als_info.als_cur_dgain != STK3A5X_ALS_DX1))
    {
        switch (alps_data->als_info.als_cur_dgain)
        {
            case STK3A5X_ALS_DX128:
                adjust_dgain = STK3A5X_ALS_DX16;
                break;

            case STK3A5X_ALS_DX16:
                adjust_dgain = STK3A5X_ALS_DX1;
                break;

            default:
                break;
        }
    }
    else if (((alps_data->als_info.last_raw_data[0] < STK3A5X_SW_AGC_ALS_IT_LTD) &&
              (alps_data->als_info.last_raw_data[4] < STK3A5X_SW_AGC_ALS_IT_LTD)) &&
             (alps_data->als_info.als_cur_dgain != STK3A5X_ALS_DX128))
    {
        switch (alps_data->als_info.als_cur_dgain)
        {
            case STK3A5X_ALS_DX1:
                adjust_dgain = STK3A5X_ALS_DX16;
                break;

            case STK3A5X_ALS_DX16:
                adjust_dgain = STK3A5X_ALS_DX128;
                break;

            default:
                break;
        }
    }

    if (alps_data->als_info.als_cur_dgain == adjust_dgain)
    {
        return ret;
    }

    STK_LOG("ALS = %d, C = %d", alps_data->als_info.last_raw_data[0], alps_data->als_info.last_raw_data[4]);
    STK_LOG("Original dgain = %d, set new dgain = %d", alps_data->als_info.als_cur_dgain, adjust_dgain);
    ret = stk3a5x_als_set_gain(alps_data, false, 0, true, adjust_dgain);

    if (ret < 0)
    {
        STK_ERR("Adjust Gain failed");
        return ret;
    }

    alps_data->als_info.als_skip = true;

    return ret;
}
#endif //STK_ALS_SW_AGC

int32_t stk3a5x_als_set_thd(struct stk3a5x_data *alps_data, uint16_t thd_h, uint16_t thd_l)
{
    unsigned char val[4];
    int ret;
    val[0] = (thd_h & 0xFF00) >> 8;
    val[1] = thd_h & 0x00FF;
    val[2] = (thd_l & 0xFF00) >> 8;
    val[3] = thd_l & 0x00FF;
    ret = STK_REG_WRITE_BLOCK(alps_data, STK3A5X_REG_THDH1_ALS, val, sizeof(val));

    if (ret < 0)
    {
        STK_ERR("fail, ret=%d", ret);
    }

    return ret;
}
#endif //STK_ALS_ENABLE

#ifdef STK_PS_ENABLE
int32_t stk3a5x_ps_set_thd(struct stk3a5x_data *alps_data, uint16_t thd_h, uint16_t thd_l)
{
    unsigned char val[4];
    int ret;
    val[0] = (thd_h & 0xFF00) >> 8;
    val[1] = thd_h & 0x00FF;
    val[2] = (thd_l & 0xFF00) >> 8;
    val[3] = thd_l & 0x00FF;
    STK_LOG("thd_h = %d, thd_l = %d", thd_h, thd_l);
    ret = STK_REG_WRITE_BLOCK(alps_data, STK3A5X_REG_THDH1_PS, val, sizeof(val));

    if (ret < 0)
        STK_ERR("fail, ret=%d", ret);

    return ret;
}
#endif

/****************************************************************************************************
* ALS control API
****************************************************************************************************/
#ifdef STK_ALS_ENABLE
static void stk3a5x_als_set_new_thd(struct stk3a5x_data *alps_data, uint16_t alscode)
{
    uint16_t high_thd, low_thd;
    high_thd = (alscode + STK3A5X_ALS_THRESHOLD > 65535) ? 65535 : alscode + STK3A5X_ALS_THRESHOLD;
    low_thd  = (alscode > STK3A5X_ALS_THRESHOLD) ? (alscode - STK3A5X_ALS_THRESHOLD) : 0;
    alps_data->als_info.als_threshold_high = high_thd;
    alps_data->als_info.als_threshold_low = low_thd;
    stk3a5x_als_set_thd(alps_data, (uint16_t)high_thd, (uint16_t)low_thd);
}

int32_t stk3a5x_als_get_data(struct stk3a5x_data *alps_data)
{
    uint8_t  raw_data[10];
    uint16_t als_raw_data[5];
    int      loop_count;
    int      err = 0;

    stk3a5x_dump_reg(alps_data);

    err = STK_REG_READ_BLOCK(alps_data, STK3A5X_REG_DATA1_ALS, 10, &raw_data[0]);

    if (err < 0)
    {
        return err;
    }

    for (loop_count = 0; loop_count < (sizeof(als_raw_data) / sizeof(als_raw_data[0])); loop_count++)
    {
        *(als_raw_data + loop_count ) = (*(raw_data + (2 * loop_count)) << 8 | *(raw_data + (2 * loop_count + 1) ));
    }

#ifdef STK_ALS_SKIP

    if (alps_data->als_info.als_skip == true)
    {
        alps_data->als_info.als_skip = false;
        alps_data->als_info.last_lux = als_raw_data[0] * alps_data->als_info.scale / 1000;
        STK_LOG("als skip data = %d ", alps_data->als_info.last_lux);
        return err;
    }

#endif

    if (alps_data->als_info.is_dri)
    {
        stk3a5x_als_set_new_thd(alps_data, alps_data->als_info.last_raw_data[0]);
    }

    memcpy(alps_data->als_info.origine_data, als_raw_data, sizeof(alps_data->als_info.origine_data));
    memcpy(alps_data->als_info.last_raw_data, als_raw_data, sizeof(alps_data->als_info.last_raw_data));
#ifdef STK_ALS_SW_AGC
    alps_data->als_info.last_lux = (int)als_raw_data[0] * 128 / alps_data->als_info.als_cur_dgain * alps_data->als_info.scale / 1000;
    stk3a5x_als_gain_control_L(alps_data);
#else
    alps_data->als_info.last_lux = (int)als_raw_data[0] * alps_data->als_info.scale / 1000;
#endif
    STK_LOG("Lux = %d, ALS = %d, G = %d, C = %d", alps_data->als_info.last_lux, als_raw_data[0], als_raw_data[2], als_raw_data[4]);

    STK_LOG("Dgain = %d, Scale = %d", alps_data->als_info.als_cur_dgain, alps_data->als_info.scale);

    STK3A5X_ALS_REPORT(alps_data, alps_data->als_info.last_lux);
    return err;
}
#ifdef STK_ALS_SKIP
void stk3a5x_als_skip_task(void *alpsdata)
{
    struct stk3a5x_data *alps_data = (struct stk3a5x_data*)alpsdata;
    int32_t ret = 0;
    uint8_t flag_value;
    ret = STK_REG_READ(alps_data, STK3A5X_REG_FLAG, &flag_value);

    if (ret < 0)
    {
        STK_ERR("i2c failed");
        return;
    }

    if (alps_data->als_info.enable && alps_data->als_info.is_dri)
    {
        if (flag_value & STK3A5X_FLG_ALSDR_MASK)
        {
            stk3a5x_als_get_data(alps_data);
        }
        else
        {
            STK_ERR("ALS data was not ready");
        }

        if (alps_data->als_info.als_skip == false)
        {
            stk3a5x_stop_timer(alps_data, STK3A5X_SKIP_TIMER_ALS);
            STK_REG_READ(alps_data, STK3A5X_REG_INTCTRL1, &flag_value);
            flag_value |= STK3A5X_INT_ALS_MASK;
            stk3a5x_als_set_thd(alps_data, 0x0, 0xFFFF);
            ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                            STK3A5X_REG_INTCTRL1,
                                            flag_value,
                                            0xFF);

            if (ret < 0)
                STK_ERR("fail, ret=%d", ret);
        }
    }
}
#endif

static int32_t stk3a5x_als_enable(struct stk3a5x_data *alps_data, bool en)
{
    int32_t ret = 0;
    uint8_t reg_value = 0;
#ifdef STK_PERIOD_REFRESH
    uint8_t time_reg_value = 0;
#endif

    if (alps_data->als_info.enable == en)
    {
        STK_LOG("ALS already set");
        return ret;
    }

    ret = STK_REG_READ(alps_data, STK3A5X_REG_STATE, &reg_value);

    if (ret < 0)
    {
        return ret;
    }

    reg_value &= (~(STK3A5X_STATE_EN_WAIT_MASK | STK3A5X_STATE_EN_ALS_MASK));

    if (en)
    {
        reg_value |= STK3A5X_STATE_EN_ALS_MASK;
#ifdef STK_PERIOD_REFRESH

        if (alps_data->ps_info.enable
#ifdef STK_PS_CALI
            || alps_data->ps_info.cali_enable
#endif
           )
        {
            STK_LOG("Setup wait_time is 1.54ms");
            reg_value |= STK3A5X_STATE_EN_WAIT_MASK;
            ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                            STK3A5X_REG_WAIT,
                                            0x0,
                                            0xFF);

            if (ret < 0)
            {
                return ret;
            }
        }

#endif
    }
    else
    {
#ifdef STK_ALS_CALI

        if (alps_data->als_info.cali_enable)
        {
            reg_value |= STK3A5X_STATE_EN_ALS_MASK;
        }

#endif

        if (alps_data->ps_info.enable
#ifdef STK_PS_CALI
            || alps_data->ps_info.cali_enable
#endif
           )
        {
            if ((reg_value & STK3A5X_STATE_EN_ALS_MASK) != STK3A5X_STATE_EN_ALS_MASK)
            {
                reg_value |= STK3A5X_STATE_EN_WAIT_MASK;
            }

#ifdef STK_PERIOD_REFRESH

            if ((reg_value & STK3A5X_STATE_EN_ALS_MASK) == STK3A5X_STATE_EN_ALS_MASK)
            {
                reg_value |= STK3A5X_STATE_EN_WAIT_MASK;
                STK_LOG("Setup wait_time is 1.54ms");
                time_reg_value = 0;
            }
            else
            {
                STK_LOG("Setup wait_time is default");
                time_reg_value = STK3A5X_WAIT50;
            }

            ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                            STK3A5X_REG_WAIT,
                                            time_reg_value,
                                            0xFF);

            if (ret < 0)
            {
                return ret;
            }

#endif
        }
    }

    ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                    STK3A5X_REG_STATE,
                                    reg_value,
                                    0xFF);

    if (ret < 0)
    {
        return ret;
    }

    alps_data->als_info.enable = en;

#ifdef STK_ALS_SKIP
    alps_data->als_info.als_skip = en;
#endif
    return ret;
}
#endif
/****************************************************************************************************
* PS control API
****************************************************************************************************/
#ifdef STK_PS_ENABLE
static int32_t stk3a5x_ps_val(struct stk3a5x_data *alps_data)
{
    int32_t ret = 0;
    uint8_t ps_invalid_flag, bgir_raw_data[4] = {0};
    bool bgir_out_of_range = false;
    uint8_t i;
    alps_data->ps_info.is_bgir_valid = true;
    ret = STK_REG_READ(alps_data, 0xA7, &ps_invalid_flag);

    if (ret < 0)
    {
        STK_ERR("read i2c (0xA7) error");
        return ret;
    }

    ret = STK_REG_READ_BLOCK(alps_data, 0x34, 4, &bgir_raw_data[0]);

    if (ret < 0)
    {
        STK_ERR("read block i2c (0x34) error");
        return ret;
    }

    for (i = 0; i < 4; i++)
    {
        if ((*(bgir_raw_data + i) & 0x7F) >= STK3A5X_PS_BGIR_THRESHOLD)
        {
            bgir_out_of_range = true;
            STK_ERR("BGIR invalid, bgir[%d] = 0x%X", i, (*(bgir_raw_data + i) & 0x7F));
            break;
        }
    }

    if ( ((ps_invalid_flag >> 5) & 0x1) || bgir_out_of_range)
    {
        alps_data->ps_info.is_bgir_valid = false;
    }

    return ret;
}

static int32_t stk3a5x_ps_notify(struct stk3a5x_data *alps_data, uint16_t ps_raw, uint8_t flag)
{
    alps_data->ps_info.ps_report = false;

    if (flag & STK3A5X_FLG_NF_MASK)
    {
        if (alps_data->ps_info.last_nearby != STK3A5X_PRX_FAR_AWAY)
        {
            alps_data->ps_info.ps_report = true;
        }

        alps_data->ps_info.last_nearby = STK3A5X_PRX_FAR_AWAY;
    }
    else
    {
        if (alps_data->ps_info.last_nearby != STK3A5X_PRX_NEAR_BY)
        {
            alps_data->ps_info.ps_report = true;
        }

        alps_data->ps_info.last_nearby = STK3A5X_PRX_NEAR_BY;
    }

    if (alps_data->ps_info.ps_report)
    {
        STK3A5X_PS_REPORT(alps_data, alps_data->ps_info.last_nearby);
    }

    return 0;
}

int32_t stk3a5x_ps_get_data(struct stk3a5x_data *alps_data, uint8_t flag)
{
    int32_t ret = 0;
    uint8_t reg_value[2];

    if ((flag >> 6) & 0x1)
    {
        ret = STK_REG_READ_BLOCK(alps_data, STK3A5X_REG_DATA1_PS, 2, &reg_value[0]);

        if (ret < 0)
        {
            STK_ERR("fail, ret=%d", ret);
            return ret;
        }

        alps_data->ps_info.last_raw_data = (reg_value[0] << 8 | reg_value[1]);
        STK_LOG("ps data = %u ", alps_data->ps_info.last_raw_data);
    }

    ret = stk3a5x_ps_notify(alps_data, alps_data->ps_info.last_raw_data, flag);
    return ret;
}

static int32_t stk3a5x_ps_enable(struct stk3a5x_data *alps_data, bool en)
{
    int32_t ret = 0;
    uint8_t reg_value = 0;

    if (alps_data->ps_info.enable == en)
    {
        STK_ERR("PS already set");
        return ret;
    }

    stk3a5x_ps_set_thd(alps_data, alps_data->ps_info.thd_near, alps_data->ps_info.thd_far);

    if (ret < 0)
    {
        return ret;
    }

    ret = STK_REG_READ(alps_data, STK3A5X_REG_STATE, &reg_value);

    if (ret < 0)
    {
        return ret;
    }

    reg_value &= (~(STK3A5X_STATE_EN_PS_MASK | STK3A5X_STATE_EN_WAIT_MASK
#ifdef STK_PERIOD_REFRESH
                    | STK3A5X_STATE_EN_INTELL_PRST_MASK
#endif
                   ));

    if (en)
    {
        if (alps_data->als_info.enable
#ifdef STK_ALS_CALI
            || alps_data->als_info.cali_enable
#endif
           )
        {
            reg_value |= STK3A5X_STATE_EN_PS_MASK;
#ifdef STK_PERIOD_REFRESH
            reg_value |= (STK3A5X_STATE_EN_INTELL_PRST_MASK | STK3A5X_STATE_EN_WAIT_MASK);
            STK_ERR("Setup wait_time is 1.54ms");
            ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                            STK3A5X_REG_WAIT,
                                            0x0,
                                            0xFF);

            if (ret < 0)
            {
                return ret;
            }

#endif
        }
        else
        {
            reg_value |= (STK3A5X_STATE_EN_WAIT_MASK | STK3A5X_STATE_EN_PS_MASK);
#ifdef STK_PERIOD_REFRESH
            reg_value |= STK3A5X_STATE_EN_INTELL_PRST_MASK;
            STK_ERR("Setup wait_time is 50ms");
            ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                            STK3A5X_REG_WAIT,
                                            STK3A5X_WAIT50,
                                            0xFF);

            if (ret < 0)
            {
                return ret;
            }

#endif
        }
    }
    else
    {
        if (false
#ifdef STK_PS_CALI
            || alps_data->ps_info.cali_enable
#endif
           )
        {
            reg_value |= STK3A5X_STATE_EN_PS_MASK;

            if (!alps_data->als_info.enable
#ifdef STK_ALS_CALI
                && !alps_data->als_info.cali_enable
#endif
               )
            {
                reg_value |= STK3A5X_STATE_EN_WAIT_MASK;
                STK_ERR("Setup wait_time is default");
                ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                                STK3A5X_REG_WAIT,
                                                STK3A5X_WAIT50,
                                                0xFF);

                if (ret < 0)
                {
                    return ret;
                }
            }

#ifdef STK_PERIOD_REFRESH
            reg_value |= (STK3A5X_STATE_EN_INTELL_PRST_MASK | STK3A5X_STATE_EN_WAIT_MASK);

            if (alps_data->als_info.enable)
            {
                STK_ERR("Setup wait_time is 1.54ms");
                ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                                STK3A5X_REG_WAIT,
                                                0x0,
                                                0xFF);

                if (ret < 0)
                {
                    return ret;
                }
            }

#endif
        }

        alps_data->ps_info.last_nearby              = STK3A5X_PRX_NEAR_BY_UNKNOWN;
        alps_data->ps_info.last_raw_data            = 0;
#ifdef STK_TUNE0

        if (alps_data->tune0_timer_info.is_exist)
        {
            stk3a5x_stop_timer(alps_data, STK3A5X_TUNE0_TIMER);
        }

        stk_prx_dynamicK_reset(&alps_data->ps_info.tune0_info);
#endif
    }

    ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                    STK3A5X_REG_STATE,
                                    reg_value,
                                    0xFF);

    if (ret < 0)
    {
        return ret;
    }

    alps_data->ps_info.enable = en;

    return ret;
}

int32_t stk3a5x_ps_get_data_without_notify(struct stk3a5x_data *alps_data, uint16_t *raw_data)
{
    int32_t err = 0;
    uint8_t reg_value[3];
    err = STK_REG_READ_BLOCK(alps_data, STK3A5X_REG_FLAG, 3, reg_value);

    if (err < 0)
    {
        STK_ERR("fail, ret=%d", err);
        return err;
    }

    *raw_data = (reg_value[1] << 8 | reg_value[2]);
    alps_data->ps_info.last_raw_data = *raw_data;
    return err;
}

#ifdef STK_TUNE0
void stk3a5x_ps_dynamicK_tracking_task(void *alpsdata)
{
    struct stk3a5x_data *alps_data = (struct stk3a5x_data*)alpsdata;
    int ret;
    uint16_t raw_data;
    uint16_t ps_thd_h = 0, ps_thd_l = 0;

    if (!alps_data->ps_info.enable)
        return;

    ret = stk3a5x_ps_val(alps_data);

    if ((ret < 0) || (alps_data->ps_info.is_bgir_valid != true))
    {
        STK_ERR("fail, ret=%d", ret);
        return;
    }
    else
    {
        ret = stk3a5x_ps_get_data_without_notify(alps_data, &raw_data);

        if ((ret < 0) || (raw_data == 0))
        {
            return;
        }

        STK_ERR("raw_data = %d", raw_data);
    }

    if (alps_data->ps_info.tune0_info.psi_set != 0xFFFF)
    {
        ps_thd_h = alps_data->ps_info.thd_near;
        ps_thd_l = alps_data->ps_info.thd_far;
        stk_prx_dynamicK_tracking_recali(&alps_data->ps_info.tune0_info, raw_data,
                                         alps_data->ps_info.last_nearby,
                                         &ps_thd_h,
                                         &ps_thd_l);
    }
    else
    {
        stk_prx_dynamicK_tracking_init(&alps_data->ps_info.tune0_info, raw_data,
                                       &ps_thd_h,
                                       &ps_thd_l);
    }

    if (alps_data->ps_info.tune0_info.ps_thd_set)
    {
        STK_ERR(":ps_thd_h = %d, ps_thd_l = %d\n", ps_thd_h, ps_thd_l);
        alps_data->ps_info.thd_near = ps_thd_h;
        alps_data->ps_info.thd_far = ps_thd_l;
        stk3a5x_ps_set_thd(alps_data, alps_data->ps_info.thd_near, alps_data->ps_info.thd_far);
        alps_data->ps_info.tune0_info.ps_thd_set = false;
    }
}
#endif
#endif

void stk3a5x_get_data_polling(void *alpsdata)
{
    struct stk3a5x_data *alps_data = (struct stk3a5x_data*)alpsdata;
    int err = 0;
    uint8_t flag_value;
    err = STK_REG_READ(alps_data, STK3A5X_REG_FLAG, &flag_value);

    if (err < 0)
    {
        STK_ERR("i2c failed");
        return;
    }

#ifdef STK_ALS_ENABLE

    if (alps_data->als_info.enable && !alps_data->als_info.is_dri)
    {
        if (flag_value & STK3A5X_FLG_ALSDR_MASK)
        {
            //STK_DBG("ALS data ready");
            stk3a5x_als_get_data(alps_data);
        }
        else
        {
            STK_LOG("ALS data was not ready");
        }
    }

#endif
#ifdef STK_PS_ENABLE

    if (alps_data->ps_info.enable && !alps_data->ps_info.is_dri)
    {
        STK_LOG("PS data ready");
        stk3a5x_ps_get_data(alps_data, flag_value);
    }

#endif
}

void stk3a5x_get_data_dri(void *alpsdata)
{
    struct stk3a5x_data *alps_data = (struct stk3a5x_data*)alpsdata;
    uint8_t valid_int_flag = STK3A5X_FLG_ALSINT_MASK | STK3A5X_FLG_PSINT_MASK;
    int32_t err;
    uint8_t flag_reg;
    STK_TIMER_BUSY_WAIT(alps_data, 2, MS_DELAY);
    err = STK_REG_READ(alps_data, STK3A5X_REG_FLAG, &flag_reg);

    if (err < 0)
    {
        STK_ERR("Read flag failed");
        return;
    }

    err = stk3a5x_clr_flag(alps_data, flag_reg, (flag_reg & valid_int_flag));

    if (err < 0)
        return;

#ifdef STK_ALS_ENABLE

    if (flag_reg & STK3A5X_FLG_ALSINT_MASK)
    {
        stk3a5x_als_get_data(alps_data);
    }

#endif
#ifdef STK_PS_ENABLE

    if (flag_reg & STK3A5X_FLG_PSINT_MASK)
    {
        stk3a5x_ps_get_data(alps_data, flag_reg);
    }

#endif
    return;
}

/****************************************************************************************************
* Common control API
****************************************************************************************************/
static void stk3a5x_init_para(struct stk3a5x_data *alps_data,
                              stk3a5x_sensor_type sensor_type)
{
#ifdef STK_ALS_ENABLE

    if ((sensor_type == STK3A5X_ALS) || (sensor_type == STK3A5X_ALL))
    {
        memset(&alps_data->als_info, 0, sizeof(alps_data->als_info));
        alps_data->als_info.first_init  = true;
        alps_data->als_info.is_dri      = (alps_data->pdata->als_is_dri == 1) ? true : false;
#ifdef STK_ALS_CALI

        if (alps_data->cali_info.cali_para.als_version != 0)
        {
            alps_data->als_info.scale = alps_data->cali_info.cali_para.als_scale;
        }
        else
#endif
        {
            alps_data->als_info.scale = 1000; //should be fixed
        }

#ifdef STK_ALS_SKIP
        alps_data->als_skip_timer_info.is_exist = false;
        alps_data->als_skip_timer_info.is_active = false;
#endif
    }

#endif
#ifdef STK_PS_ENABLE

    if ((sensor_type == STK3A5X_PS) || (sensor_type == STK3A5X_ALL))
    {
        memset(&alps_data->ps_info, 0, sizeof(alps_data->ps_info));
        alps_data->ps_info.fac_ct               = STK3A5X_DEFAULT_CT;
        alps_data->ps_info.is_dri               = (alps_data->pdata->ps_is_dri == 1) ? true : false;
        alps_data->ps_info.first_init           = true;
        alps_data->ps_info.ps_report            = true;
        alps_data->ps_info.is_bgir_valid        = true;
        alps_data->ps_info.last_nearby          = STK3A5X_PRX_NEAR_BY_UNKNOWN;
#ifdef STK_TUNE0
        stk_prx_dynamicK_init(&alps_data->ps_info.tune0_info, STK3A5X_HT_N_CT, STK3A5X_LT_N_CT);
#endif
#ifdef STK_PS_CALI
        alps_data->ps_info.ps_cali_data[0]      = 0;
        alps_data->ps_info.ps_cali_data[1]      = 0;
        alps_data->ps_info.ps_cali_data[2]      = 9999;
#endif
    }

#endif
#if defined(STK_ALS_ENABLE) || defined(STK_PS_ENABLE)

    if (alps_data->als_info.is_dri | alps_data->ps_info.is_dri)
    {
        alps_data->gpio_info.int_pin = alps_data->pdata->int_pin;
    }

#endif
}

int32_t stk3a5x_alps_set_config(struct stk3a5x_data *alps_data, stk3a5x_sensor_type sensor_type, bool en)
{
    bool is_irq = false;
    int32_t ret = 0;
#ifdef STK_TUNE0
    uint16_t ps_thd_h = 0, ps_thd_l = 0;
#endif

    if (alps_data->first_init)
    {
        stk3a5x_request_registry(alps_data);
        stk3a5x_init_para(alps_data, STK3A5X_ALL);
        alps_data->first_init = false;
#ifdef STK_ALS_ENABLE
        stk3a5x_als_get_gain(alps_data);
#endif
    }

#ifdef STK_ALS_ENABLE

    if (sensor_type == STK3A5X_ALS)
    {
        if (alps_data->als_info.enable == en)
        {
            STK_ERR("ALS status is same (%d)", en);
            return 0;
        }

        //To-Do: ODR setting
        if (en && alps_data->als_info.is_dri)
        {
            is_irq = true;
        }
    }

#endif
#ifdef STK_PS_ENABLE

    if (sensor_type == STK3A5X_PS)
    {
        if (alps_data->ps_info.enable == en)
        {
            STK_ERR("PS status is same (%d)", en);
            return 0;
        }

        if (en && alps_data->ps_info.first_init)
        {
#ifdef STK_TUNE0

            if (!alps_data->tune0_timer_info.is_exist)
            {
                // register tune0 timer
                stk3a5x_register_timer(alps_data, STK3A5X_TUNE0_TIMER);
            }

#endif
            alps_data->ps_info.first_init = false;
        }

        if (en && alps_data->ps_info.is_dri)
        {
            is_irq = true;
        }
    }

#endif

    if (
#if defined(STK_ALS_ENABLE) || defined(STK_PS_ENABLE)
        (alps_data->als_info.is_dri | alps_data->ps_info.is_dri) &&
#endif
        is_irq)
    {
#ifdef STK_ALS_ENABLE

        if (is_irq && alps_data->als_info.is_dri && (sensor_type == STK3A5X_ALS))
        {
#ifdef STK_ALS_SKIP

            if ((!alps_data->als_skip_timer_info.is_exist) && en)
            {
                STK_LOG("register ALS skip timer");
                stk3a5x_register_timer(alps_data, STK3A5X_SKIP_TIMER_ALS);
                stk3a5x_start_timer(alps_data, STK3A5X_SKIP_TIMER_ALS);
            }

#else
            STK_ERR("ALS DRI SETTING");
            stk3a5x_als_set_thd(alps_data, 0x0, 0xFFFF);
            ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                            STK3A5X_REG_INTCTRL1,
                                            STK3A5X_INT_ALS_MASK,
                                            STK3A5X_INT_ALS_MASK);

            if (ret < 0)
            {
                STK_ERR("ALS set INT fail");
                return ret;
            }

#endif
        }

#endif
#ifdef STK_PS_ENABLE

        if (is_irq && alps_data->ps_info.is_dri && (sensor_type == STK3A5X_PS))
        {
            STK_ERR("PS DRI SETTING");
            ret = STK_REG_READ_MODIFY_WRITE(alps_data,
                                            STK3A5X_REG_INTCTRL1,
                                            0x01,
                                            0x07);

            if (ret < 0)
            {
                STK_ERR("PS set INT fail");
                return ret;
            }
        }

#endif
        stk3a5x_register_interrupt(alps_data);
        STK_GPIO_IRQ_START(alps_data, &alps_data->gpio_info);
    }
    else
    {
        if (en)
        {
            STK_ERR("ALPS Timer SETTING");

            if (!alps_data->alps_timer_info.is_exist)
            {
                stk3a5x_register_timer(alps_data, STK3A5X_DATA_TIMER_ALPS);
            }

            if (!alps_data->alps_timer_info.is_active)
            {
                stk3a5x_start_timer(alps_data, STK3A5X_DATA_TIMER_ALPS);
            }
        }
    }

#ifdef STK_ALS_ENABLE

    if (sensor_type == STK3A5X_ALS)
    {
        stk3a5x_als_enable(alps_data, en);
#ifdef STK_ALS_SW_AGC
        stk3a5x_als_set_gain(alps_data, false, 0, true, STK3A5X_ALS_DX128);
#endif
    }

#endif
#ifdef STK_PS_ENABLE

    if (sensor_type == STK3A5X_PS)
    {
#ifdef STK_TUNE0

        if (alps_data->ps_info.tune0_info.last_ps_psi != 0xFFFF)
        {
            stk_prx_dynamicK_update(&alps_data->ps_info.tune0_info, &ps_thd_h, &ps_thd_l);
            alps_data->ps_info.thd_near  = ps_thd_h;
            alps_data->ps_info.thd_far   = ps_thd_l;
        }
        else
#endif
        {
            alps_data->ps_info.thd_near         = (alps_data->ps_info.fac_ct * STK3A5X_PS_BOOT_THD_RATIO) + STK3A5X_HT_N_CT;
            alps_data->ps_info.thd_far          = (alps_data->ps_info.fac_ct * STK3A5X_PS_BOOT_THD_RATIO) + STK3A5X_LT_N_CT;
        }

        stk3a5x_ps_enable(alps_data, en);
#ifdef STK_TUNE0

        if (en == true)
        {
            if (!alps_data->tune0_timer_info.is_active)
            {
                stk3a5x_start_timer(alps_data, STK3A5X_TUNE0_TIMER);
            }
        }

#endif
    }

#endif

    if (!en &&  !alps_data->als_info.enable &&  !alps_data->ps_info.enable)
    {
        stk3a5x_stop_timer(alps_data, STK3A5X_DATA_TIMER_ALPS);
    }

    stk3a5x_dump_reg(alps_data);
    return 0;
}

/****************************************************************************************************
* ALPS setting API
****************************************************************************************************/
static int32_t stk3a5x_check_pid(struct stk3a5x_data *alps_data)
{
    uint8_t value;
    uint16_t i = 0, pid_num = (sizeof(stk3a5x_pid_list) / sizeof(stk3a5x_pid_list[0]));
    int err;
    err = STK_REG_READ(alps_data, STK3A5X_REG_PDT_ID, &value);

    if (err < 0)
    {
        STK_ERR("fail, ret=%d", err);
        return err;
    }

    for (i = 0; i < pid_num; i++)
    {
        if (value == stk3a5x_pid_list[i])
        {
            STK_LOG("PID = 0x%x", value);
            return 0;
        }
    }

    return -1;
}

static int32_t stk3a5x_software_reset(struct stk3a5x_data *alps_data)
{
    int32_t r;
    r = STK_REG_WRITE(alps_data, STK3A5X_REG_SW_RESET, 0x0);

    if (r < 0)
    {
        STK_ERR("software reset: read error after reset");
        return r;
    }

    STK_TIMER_BUSY_WAIT(alps_data, 15, MS_DELAY);
    return 0;
}

int32_t stk3a5x_init_client(struct stk3a5x_data *alps_data)
{
    int err;
    err = stk3a5x_software_reset(alps_data);

    if (err < 0)
    {
        STK_ERR("software reset error, err=%d", err);
        return err;
    }

    err = stk3a5x_check_pid(alps_data);

    if (err < 0)
    {
        STK_ERR("stk3a5x_check_pid error, err=%d", err);
        return err;
    }

    err = stk3a5x_init_all_reg(alps_data, true);

    if (err < 0)
    {
        STK_ERR("stk3a5x_init_all_reg error, err=%d", err);
        return err;
    }

    alps_data->first_init = true;
    stk3a5x_dump_reg(alps_data);
    return 0;
}