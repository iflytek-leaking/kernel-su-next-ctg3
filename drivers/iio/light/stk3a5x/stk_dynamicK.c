#include "stk_dynamicK.h"

static void stk_prx_smudge_judgement(stk_tune0_info *tune0_info, uint16_t ps_raw_data, uint16_t *ps_threshold_high, uint16_t *ps_threshold_low)
{
    uint16_t raw_data = 0;

    if (ps_raw_data > tune0_info->psi)
    {
        raw_data = ps_raw_data - tune0_info->psi;
    }

    if (((uint32_t)(STK_ABS(raw_data)) > STK_SMUDGE_DIFF) && (tune0_info->smudge_update == false) && (tune0_info->psi != 0xFFFF))
    {
        *ps_threshold_high          = tune0_info->psi + tune0_info->ht_n_ct * STK_SMUDGE_RATIO;
        *ps_threshold_low           = tune0_info->psi + tune0_info->lt_n_ct * STK_SMUDGE_RATIO;
        tune0_info->smudge_update   = true;
        tune0_info->ps_thd_set      = true;
    }
}

static void stk_prx_dynamicK_default_value(stk_tune0_info *tune0_info)
{
    tune0_info->ps_stat_data[0] = 0;
    tune0_info->ps_stat_data[1] = 0;
    tune0_info->ps_stat_data[2] = 9999;
    tune0_info->data_count      = 0;
}

static void stk_prx_dynamicK_threshold_reset(stk_tune0_info *tune0_info, uint16_t ps_raw_data)
{
    if (ps_raw_data > tune0_info->ps_stat_data[0])
        tune0_info->ps_stat_data[0] = ps_raw_data;

    if (ps_raw_data < tune0_info->ps_stat_data[2])
        tune0_info->ps_stat_data[2] = ps_raw_data;
}

static void stk_prx_dynamicK_tracking_max_min(stk_tune0_info *tune0_info, uint16_t word_data)
{
    if (word_data > tune0_info->psa)
    {
        tune0_info->psa = word_data;
    }

    if (word_data < tune0_info->psi)
    {
        tune0_info->psi = word_data;
    }
}

void stk_prx_dynamicK_tracking_recali(stk_tune0_info *tune0_info,
                                      uint16_t word_data,
                                      int32_t ps_status,
                                      uint16_t *ps_thd_h,
                                      uint16_t *ps_thd_l)
{
    uint16_t ct_value;

    if (ps_status == STK_PROX_STATE_FAR)
    {
        tune0_info->ps_stat_data[1] += word_data;
        stk_prx_dynamicK_threshold_reset(tune0_info, word_data);
        tune0_info->data_count ++;

        if (tune0_info->data_count == STK_TRACKING_QUANTI)
        {
            tune0_info->ps_stat_data[1] /= tune0_info->data_count;
            ct_value = (uint16_t)(*ps_thd_h - STK_HT_N_CT);
            STK_DBG(":ct_value = %d, word_data = %d\n", ct_value, word_data);

            if (((uint16_t)tune0_info->ps_stat_data[1] < ct_value) &&
                ((ct_value - (uint16_t)tune0_info->ps_stat_data[1]) >= 5) &&
                ((tune0_info->ps_stat_data[0] - tune0_info->ps_stat_data[2]) <= STK_QUANTI_RANGE))
            {
                STK_LOG(":ps variation = %d\n", (tune0_info->ps_stat_data[0] - tune0_info->ps_stat_data[2]));
                *ps_thd_h                   = (uint16_t)tune0_info->ps_stat_data[1] + tune0_info->ht_n_ct;
                *ps_thd_l                   = (uint16_t)tune0_info->ps_stat_data[1] + tune0_info->lt_n_ct;
                tune0_info->psi             = (uint16_t)tune0_info->ps_stat_data[1];
                tune0_info->smudge_update   = false;
                tune0_info->ps_thd_set      = true;
            }

            stk_prx_dynamicK_default_value(tune0_info);
        }
    }
    else
    {
        stk_prx_dynamicK_default_value(tune0_info);
        stk_prx_smudge_judgement(tune0_info, word_data, ps_thd_h, ps_thd_l);
    }
}

void stk_prx_dynamicK_tracking_init(stk_tune0_info *tune0_info,
                                    uint16_t word_data,
                                    uint16_t *ps_thd_h,
                                    uint16_t *ps_thd_l)
{
    uint16_t diff;
    stk_prx_dynamicK_tracking_max_min(tune0_info, word_data);
    diff = tune0_info->psa - tune0_info->psi;

    if (diff > STK_MAX_MIN_DIFF)
    {
        tune0_info->psi_set     = tune0_info->psi;
        *ps_thd_h               = tune0_info->psi + tune0_info->ht_n_ct;
        *ps_thd_l               = tune0_info->psi + tune0_info->lt_n_ct;
        tune0_info->ps_thd_set  = true;
    }
}

void stk_prx_dynamicK_update(stk_tune0_info *tune0_info, uint16_t *ps_thd_h, uint16_t *ps_thd_l)
{
    tune0_info->psi     = tune0_info->last_ps_psi;
    tune0_info->psi_set = tune0_info->psi;
    *ps_thd_h           = tune0_info->psi + tune0_info->ht_n_ct;
    *ps_thd_l           = tune0_info->psi + tune0_info->lt_n_ct;
    STK_LOG("STK_TUNE0_VERSION : %X.%X.%X", (STK_TUNE0_VERSION >> 16) & 0xFF,
            (STK_TUNE0_VERSION >> 8) & 0xFF,
            STK_TUNE0_VERSION & 0xFF);
}

void stk_prx_dynamicK_reset(stk_tune0_info *tune0_info)
{
    stk_prx_dynamicK_default_value(tune0_info);
    tune0_info->smudge_update   = false;
    tune0_info->smudge_count    = 0;
    tune0_info->psa             = 0x0;

    if (tune0_info->psi_set != 0xFFFF)
    {
        tune0_info->last_ps_psi = tune0_info->psi;
    }
}

void stk_prx_dynamicK_init(stk_tune0_info *tune0_info, uint16_t ht_n_ct, uint16_t lt_n_ct)
{
    tune0_info->ht_n_ct         = ht_n_ct;
    tune0_info->lt_n_ct         = lt_n_ct;
    tune0_info->psi_set         = 0xFFFF;
    tune0_info->smudge_update   = false;
    tune0_info->smudge_count    = 0;
    tune0_info->psa             = 0x0;
    tune0_info->psi             = 0xFFFF;
    tune0_info->last_ps_psi     = 0xFFFF;
    stk_prx_dynamicK_default_value(tune0_info);
    STK_LOG("STK_TUNE0_VERSION : %X.%X.%X", (STK_TUNE0_VERSION >> 16) & 0xFF,
            (STK_TUNE0_VERSION >> 8) & 0xFF,
            STK_TUNE0_VERSION & 0xFF);
}

