/*===================================================================================
*
*   Change Log:
*
*       EDIT HISTORY
*
*       Jun 14 2023 STK - 1.0.0
*           - Separate Tune0 function.
*       Jun 28 2023 STK - 2.0.0
*           - Separate Tune0 init & reset.
*           - Modify ABS define.
*       Jul 06 2023 STK - 2.1.0
*           - Remove unnecessary define.
*       Jul 06 2023 STK - 2.2.0
*           - Function rename.
*       Jul 24 2023 STK - 2.3.0
*           - Change file name in annotation.
===================================================================================*/

#ifndef __STK_TUNE0_VER_H__
#define __STK_TUNE0_VER_H__

// 32-bit version number represented as major[31:16].minor[15:8].rev[7:0]
#define STK_TUNE0_MAJOR                 2
#define STK_TUNE0_MINOR                 3
#define STK_TUNE0_REV                   0
#define STK_TUNE0_VERSION              ((STK_TUNE0_MAJOR << 16) | (STK_TUNE0_MINOR << 8) | STK_TUNE0_REV)

#endif

