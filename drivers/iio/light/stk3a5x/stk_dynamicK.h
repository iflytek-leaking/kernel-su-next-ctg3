#ifndef _STK_TUNE0_H_
#define _STK_TUNE0_H_

#include "common_define.h"
#include "stk_dynamicK_ver.h"
/****************************************************************
 * @file stk_dynamicK.h
 *
 * stk autok algorithm (header file)
 *
 * Copyright (c) 2016-2022 Sensortek Technologies, Inc.
 * All Rights Reserved.
 * Confidential and Proprietary - sensortek Technologies, Inc.
****************************************************************/

#define STK_LT_N_CT                     1700
#define STK_HT_N_CT                     2200
#define STK_TRACKING_QUANTI             4
#define STK_QUANTI_RANGE                10
#define STK_SMUDGE_DIFF                 300
#define STK_SMUDGE_NT                   3000
#define STK_SMUDGE_FT                   2500
#define STK_SMUDGE_RATIO                3
#define STK_MAX_MIN_DIFF                200
#define STK_PROX_STATE_NEAR             0
#define STK_PROX_STATE_FAR              1

typedef struct stk_tune0_info
{
    uint16_t    psa;
    uint16_t    psi;
    uint16_t    psi_set;
    uint32_t    ps_stat_data[3];
    int16_t     data_count;
    int16_t     smudge_count;
    bool        smudge_update;
    uint16_t    last_ps_psi;
    uint16_t    ht_n_ct;
    uint16_t    lt_n_ct;
    bool        ps_thd_set;
} stk_tune0_info;

void stk_prx_dynamicK_tracking_recali(stk_tune0_info *tune0_info,
                                      uint16_t word_data,
                                      int32_t ps_status,
                                      uint16_t *ps_thd_h,
                                      uint16_t *ps_thd_l);
void stk_prx_dynamicK_tracking_init(stk_tune0_info *tune0_info,
                                    uint16_t word_data,
                                    uint16_t *ps_thd_h,
                                    uint16_t *ps_thd_l);
void stk_prx_dynamicK_update(stk_tune0_info *tune0_info, uint16_t *ps_thd_h, uint16_t *ps_thd_l);
void stk_prx_dynamicK_reset(stk_tune0_info *tune0_info);
void stk_prx_dynamicK_init(stk_tune0_info *tune0_info, uint16_t ht_n_ct, uint16_t lt_n_ct);
#endif