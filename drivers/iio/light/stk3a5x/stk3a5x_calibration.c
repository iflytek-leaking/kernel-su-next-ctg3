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

/* stk3a5x_calibration.c - stk3a5x proximity/ambient light (driver)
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

#if (defined(STK_ALS_CALI) || defined(STK_PS_CALI))
static void stk3a5x_cali_func(void *alpsdata);

static int32_t stk3a5x_register_cali_timer(struct stk3a5x_data *alps_data, stk3a5x_cali_timer_type timer_type)
{
    STK_ERR("regist 0x%X timer", timer_type);

    if (alps_data->cali_timer_info.is_active)
    {
        STK_ERR("ALS: Other calibration is running");
        return 0;
    }

    if (!alps_data->cali_timer_info.is_exist)
    {
        STK_ERR("ALS: regist cali timer");
        strcpy(alps_data->cali_timer_info.wq_name, "stk_cali_wq");
        alps_data->cali_timer_info.timer_unit = M_SECOND;
        alps_data->cali_timer_info.interval_time = 55;
        alps_data->cali_timer_info.timer_cb = stk3a5x_cali_func;
        alps_data->cali_timer_info.is_active = false;
        alps_data->cali_timer_info.is_exist = false;
        alps_data->cali_timer_info.user_data = alps_data;
        STK_TIMER_REGISTER(alps_data, &alps_data->cali_timer_info);
    }

    switch (timer_type)
    {
        case STK3A5X_CALI_TIMER_ALS: // ALS calibration timer
            alps_data->cali_info.cali_sensor = STK3A5X_CALI_TIMER_ALS;
            alps_data->cali_info.cali_status = STK3A5X_CALI_RUNNING;
            break;

        case STK3A5X_CALI_TIMER_PS: // PS calibration timer
            alps_data->cali_info.cali_sensor = STK3A5X_CALI_TIMER_PS;
            alps_data->cali_info.cali_status = STK3A5X_CALI_RUNNING;
            break;
    }

    if (!alps_data->cali_timer_info.is_active)
    {
        STK_ERR("Start cali timer");
        STK_TIMER_START(alps_data, &alps_data->cali_timer_info);
    }

    STK_ERR("Regist cali timer done");
    return 0;
}

static int32_t stk3a5x_factory_cali_ctrl_setting(uint8_t* reg_config, stk3a5x_sensor_type sensor_type)
{
    uint8_t CTRL_TYPE = 0xFF;
    uint16_t err = 0;
    STK_ERR("start");

    switch (sensor_type)
    {
        case STK3A5X_ALS:
            CTRL_TYPE = STK3A5X_REG_ALSCTRL1;
            break;

        case STK3A5X_PS:
            CTRL_TYPE = STK3A5X_REG_PSCTRL;
            break;

        default:
            STK_ERR("Unknown type");
            break;
    }

    if (CTRL_TYPE == 0xFF)
    {
        return -1;
    }

    STK_ERR("get reg setting");
    stk3a5x_get_reg_default_setting(CTRL_TYPE, &err);
    STK_ERR("get reg setting result = 0x%X", err);

    if (err > 0xFF)
    {
        return -1;
    }
    else
    {
        *reg_config = (err & 0xFF);
        return 0;
    }
}
#ifdef STK_ALS_CALI
static int32_t stk3a5x_als_get_data_without_notify(struct stk3a5x_data *alps_data, uint16_t* als_data)
{
    int32_t rv = 0;
    uint8_t  raw_data[10];
    uint16_t als_raw_data[5];
    int      loop_count;
    rv = STK_REG_READ_BLOCK(alps_data, STK3A5X_REG_DATA1_ALS, 10, &raw_data[0]);

    if (rv < 0)
    {
        STK_ERR("read i2c (0x%X) error", STK3A5X_REG_DATA1_ALS);
        return rv;
    }

    for (loop_count = 0; loop_count < (sizeof(als_raw_data) / sizeof(als_raw_data[0])); loop_count++)
    {
        *(als_raw_data + loop_count ) = (*(raw_data + (2 * loop_count)) << 8 | *(raw_data + (2 * loop_count + 1) ));
    }

    *als_data = als_raw_data[0];
    return rv;
}

static int32_t stk3a5x_als_factory_cali_enable(struct stk3a5x_data *alps_data, bool en)
{
    uint8_t als_reg_config;
    bool config_changed = false;
    int32_t rv = 0;
    STK_ERR("en = %d", en);

    if (en)
    {
        rv = stk3a5x_factory_cali_ctrl_setting(&als_reg_config, STK3A5X_ALS);

        if (rv < 0)
        {
            return rv;
        }

        rv = STK_REG_READ_MODIFY_WRITE(alps_data, STK3A5X_REG_ALSCTRL1, als_reg_config, 0xFF);

        if (rv < 0)
        {
            STK_ERR("read modify write i2c (0x%X) error", STK3A5X_REG_ALSCTRL1);
            return rv;
        }
    }

    rv = STK_REG_READ(alps_data, STK3A5X_REG_STATE, &als_reg_config);

    if (rv < 0)
    {
        return rv;
    }

    als_reg_config &= (~(STK3A5X_STATE_EN_PS_MASK | STK3A5X_STATE_EN_ALS_MASK | STK3A5X_STATE_EN_WAIT_MASK));

    if (en)
    {
        if (alps_data->als_info.enable)
        {
            STK_ERR("ALS is running, ignore!");
        }
        else
        {
            if (alps_data->ps_info.enable
#ifdef STK_PS_CALI
                || alps_data->ps_info.cali_enable
#endif
               )
            {
                als_reg_config |= (STK3A5X_STATE_EN_PS_MASK | STK3A5X_STATE_EN_ALS_MASK);
            }
            else
            {
                als_reg_config |= STK3A5X_STATE_EN_ALS_MASK;
            }

            config_changed = true;
        }
    }
    else
    {
        if (alps_data->als_info.enable)
        {
            STK_ERR("Other thread used, ignore!");
        }
        else
        {
            if (alps_data->ps_info.enable
#ifdef STK_PS_CALI
                || alps_data->ps_info.cali_enable
#endif
               )
            {
                als_reg_config |= (STK3A5X_STATE_EN_PS_MASK | STK3A5X_STATE_EN_WAIT_MASK);
            }

            config_changed = true;
        }
    }

    if (config_changed)
    {
        rv = STK_REG_READ_MODIFY_WRITE(alps_data, STK3A5X_REG_STATE, als_reg_config, 0xFF);

        if (rv < 0)
        {
            STK_ERR("read modify write i2c (0x%X) error", STK3A5X_REG_STATE);
            return rv;
        }
    }

    STK_ERR("cali enable done rv = 0x%x", rv);
    alps_data->als_info.cali_enable = en;
    return rv;
}

int32_t stk3a5x_cali_als(struct stk3a5x_data *alps_data)
{
    int32_t ret = 0;

    switch (alps_data->cali_info.cali_status)
    {
        case STK3A5X_CALI_IDLE:
            STK_ERR("idle");
            ret = stk3a5x_als_factory_cali_enable(alps_data, true);

            if (ret < 0)
            {
                STK_ERR("cali enable failed");
                return ret;
            }

            STK_ERR("cali enable Success");
            ret = stk3a5x_register_cali_timer(alps_data, STK3A5X_CALI_TIMER_ALS);
            STK_ERR("cali enable Success - 01");

            if (ret < 0)
            {
                STK_ERR("regist timer failed");
                return ret;
            }

            break;

        case STK3A5X_CALI_RUNNING:
        case STK3A5X_CALI_FAILED:
            STK_ERR("STK3A5X_CALI_RUNNING: running or failed");
            alps_data->als_info.als_cali_data = 0;
            ret = stk3a5x_als_get_data_without_notify(alps_data, &alps_data->als_info.als_cali_data);

            if (ret < 0)
            {
                STK_ERR("STK3A5X_CALI_RUNNING: get data failed");
                return ret;
            }

            if (alps_data->als_info.als_cali_data > 0)
            {
                alps_data->als_info.scale = (uint32_t)(STK3A5X_ALS_CALI_TARGET_LUX * 1000) / alps_data->als_info.als_cali_data;
                alps_data->cali_info.cali_para.als_version ++;
                alps_data->cali_info.cali_para.als_scale = alps_data->als_info.scale;
                alps_data->cali_info.cali_status = STK3A5X_CALI_DONE;
                STK_ERR("ALS scale = %d", alps_data->als_info.scale);
                ret = stk3a5x_als_factory_cali_enable(alps_data, false);

                if (ret < 0)
                {
                    STK_ERR("STK3A5X_CALI_RUNNING: cali disable failed");
                    return ret;
                }
            }
            else
            {
                alps_data->cali_info.cali_status = STK3A5X_CALI_FAILED;
                alps_data->als_info.cali_failed_count ++;

                if (alps_data->als_info.cali_failed_count >= 10)
                {
                    alps_data->cali_info.cali_status = STK3A5X_CALI_DONE;
                }
            }

            break;

        case STK3A5X_CALI_DONE:
            STK_ERR("done");

            if (alps_data->als_info.cali_failed_count < 10)
            {
                stk3a5x_update_registry(alps_data);
                STK_ERR("STK3A5X_CALI_DONE: Success");
            }
            else
            {
                STK_ERR("STK3A5X_CALI_DONE: Failed");
            }

            alps_data->cali_info.cali_status = STK3A5X_CALI_IDLE;

            if (alps_data->cali_timer_info.is_active)
            {
                STK_TIMER_STOP(alps_data, &alps_data->cali_timer_info);
            }

            break;
    }

    STK_ERR("exit");
    return ret;
}
#endif
#ifdef STK_PS_CALI
static int32_t stk3a5x_ps_factory_cali_enable(struct stk3a5x_data *alps_data, bool en)
{
    uint8_t ps_reg_config;
    bool config_changed = false;
    int32_t rv = 0;
    STK_ERR("en = %d", en);

    if (en)
    {
        rv = stk3a5x_factory_cali_ctrl_setting(&ps_reg_config, STK3A5X_PS);

        if (rv < 0)
        {
            return rv;
        }

        rv = STK_REG_READ_MODIFY_WRITE(alps_data, STK3A5X_REG_PSCTRL, ps_reg_config, 0xFF);

        if (rv < 0)
        {
            STK_ERR("read modify write i2c (0x%X) error", STK3A5X_REG_PSCTRL);
            return rv;
        }
    }

    rv = STK_REG_READ(alps_data, STK3A5X_REG_STATE, &ps_reg_config);

    if (rv < 0)
    {
        return rv;
    }

    ps_reg_config &= (~(STK3A5X_STATE_EN_PS_MASK | STK3A5X_STATE_EN_ALS_MASK | STK3A5X_STATE_EN_WAIT_MASK));

    if (en)
    {
        if (alps_data->ps_info.enable)
        {
            STK_ERR("PS is running, ignore!");
        }
        else
        {
            if (alps_data->als_info.enable
#ifdef STK_ALS_CALI
                || alps_data->als_info.cali_enable
#endif
               )
            {
                ps_reg_config |= (STK3A5X_STATE_EN_PS_MASK | STK3A5X_STATE_EN_ALS_MASK);
            }
            else
            {
                ps_reg_config |= (STK3A5X_STATE_EN_PS_MASK | STK3A5X_STATE_EN_WAIT_MASK);
            }

            config_changed = true;
        }
    }
    else
    {
        if (alps_data->ps_info.enable)
        {
            STK_ERR("Other thread used, ignore!");
        }
        else
        {
            if (alps_data->als_info.enable
#ifdef STK_ALS_CALI
                || alps_data->als_info.cali_enable
#endif
               )
            {
                ps_reg_config |= STK3A5X_STATE_EN_ALS_MASK;
            }

            config_changed = true;
        }
    }

    if (config_changed)
    {
        rv = STK_REG_READ_MODIFY_WRITE(alps_data, STK3A5X_REG_STATE, ps_reg_config, 0xFF);

        if (rv < 0)
        {
            STK_ERR("read modify write i2c (0x%X) error", STK3A5X_REG_STATE);
            return rv;
        }
    }

    STK_ERR("cali enable done rv = 0x%x", rv);
    alps_data->ps_info.cali_enable = en;
    return rv;
}

static int32_t stk3a5x_ps_factory_cali_saturation(uint16_t ps_cali_data[])
{
    int16_t diff_ps_data_ct = 0;
    int32_t ret = 0;

    if ( ps_cali_data[0] < STK3A5X_PS_CALI_MAX_CROSSTALK)
    {
        diff_ps_data_ct = ps_cali_data[0] - ps_cali_data[2];

        if (diff_ps_data_ct > STK3A5X_PS_CALI_DIFF)
        {
            STK_ERR("diff_ps_data_ct = %d", diff_ps_data_ct);
            ret = -1;
        }
    }
    else
    {
        STK_ERR("MAX_CROSSTALK");
        ret = -2;
    }

    return ret;
}

int32_t stk3a5x_cali_ps(struct stk3a5x_data *alps_data)
{
    int32_t ret = 0;
    uint16_t ps_cali_adc = 0;

    switch (alps_data->cali_info.cali_status)
    {
        case STK3A5X_CALI_IDLE:
            STK_ERR("idle");
            ret = stk3a5x_ps_factory_cali_enable(alps_data, true);

            if (ret < 0)
            {
                STK_ERR("cali enable failed");
                return ret;
            }

            alps_data->ps_info.ps_cali_data[0]  = 0;
            alps_data->ps_info.ps_cali_data[1]  = 0;
            alps_data->ps_info.ps_cali_data[2]  = 9999;
            alps_data->ps_info.ps_cali_loop     = 0;
            alps_data->ps_info.ps_cali_data_avg = 0;
            ret = stk3a5x_register_cali_timer(alps_data, STK3A5X_CALI_TIMER_PS);

            if (ret < 0)
            {
                STK_ERR("regist timer failed");
                return ret;
            }

            break;

        case STK3A5X_CALI_RUNNING:
        case STK3A5X_CALI_FAILED:
            STK_ERR("STK3A5X_CALI_RUNNING: running or failed");

            if (alps_data->ps_info.cali_failed_count >= 10)
            {
                alps_data->cali_info.cali_status = STK3A5X_CALI_DONE;
                break;
            }

            ret = stk3a5x_ps_get_data_without_notify(alps_data, &ps_cali_adc);

            if ((ps_cali_adc == 0xFFFF) || (ret < 0))
            {
                alps_data->ps_info.cali_failed_count ++;
                return ret;
            }

            alps_data->ps_info.ps_cali_data_avg += ps_cali_adc;

            if (ps_cali_adc > alps_data->ps_info.ps_cali_data[0])
            {
                alps_data->ps_info.ps_cali_data[0] = ps_cali_adc;
            }

            if (ps_cali_adc < alps_data->ps_info.ps_cali_data[2])
            {
                alps_data->ps_info.ps_cali_data[2] = ps_cali_adc;
            }

            alps_data->ps_info.ps_cali_loop ++;

            if (alps_data->ps_info.ps_cali_loop == STK3A5X_PS_CALI_TIMES)
            {
                alps_data->cali_info.cali_status = STK3A5X_CALI_DONE;
            }

            break;

        case STK3A5X_CALI_DONE:
            STK_ERR("done");
            ret = stk3a5x_ps_factory_cali_enable(alps_data, false);

            if (ret < 0)
            {
                STK_ERR("cali disable failed");
                return ret;
            }

            if (alps_data->ps_info.cali_failed_count < 10)
            {
                ret = stk3a5x_ps_factory_cali_saturation(alps_data->ps_info.ps_cali_data);

                if (ret < 0)
                {
                    STK_ERR("cali saturation");
                }
                else
                {
                    alps_data->ps_info.ps_cali_data_avg /= STK3A5X_PS_CALI_TIMES;
                    alps_data->ps_info.ps_cali_data[1]  = (uint16_t)alps_data->ps_info.ps_cali_data_avg;
                    alps_data->ps_info.thd_near         = alps_data->ps_info.ps_cali_data[0] + STK3A5X_HT_N_CT;
                    alps_data->ps_info.thd_far          = alps_data->ps_info.ps_cali_data[0] + STK3A5X_LT_N_CT;
                    alps_data->cali_info.cali_para.ps_version ++;
                    alps_data->cali_info.cali_para.ps_near_thd  = alps_data->ps_info.thd_near;
                    alps_data->cali_info.cali_para.ps_far_thd   = alps_data->ps_info.thd_far;
                    stk3a5x_update_registry(alps_data);
                }
            }
            else
            {
                STK_ERR("cali failed");
            }

            alps_data->cali_info.cali_status = STK3A5X_CALI_IDLE;

            if (alps_data->cali_timer_info.is_active)
            {
                STK_TIMER_STOP(alps_data, &alps_data->cali_timer_info);
            }

            break;
    }

    STK_ERR("exit");
    return ret;
}
#endif
static void stk3a5x_cali_func(void *alpsdata)
{
    struct stk3a5x_data *alps_data = (struct stk3a5x_data*)alpsdata;
    STK_ERR("start");

    switch (alps_data->cali_info.cali_sensor)
    {
        case STK3A5X_CALI_TIMER_ALS:
#ifdef STK_ALS_CALI
            STK_ERR("ALS");
            stk3a5x_cali_als(alps_data);
#endif
            break;

        case STK3A5X_CALI_TIMER_PS:
#ifdef STK_PS_CALI
            STK_ERR("PS");
            stk3a5x_cali_ps(alps_data);
#endif
            break;
    }
}
#endif