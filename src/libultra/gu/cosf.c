/**************************************************************************
 *									  *
 *		 Copyright (C) 1994, Silicon Graphics, Inc.		  *
 *									  *
 *  These coded instructions, statements, and computer programs  contain  *
 *  unpublished  proprietary  information of Silicon Graphics, Inc., and  *
 *  are protected by Federal copyright law.  They  may  not be disclosed  *
 *  to  third  parties  or copied or duplicated in any form, in whole or  *
 *  in part, without the prior written consent of Silicon Graphics, Inc.  *
 *									  *
 **************************************************************************/

#include "PR/ultratypes.h"
#include "PR/guint.h"

/* ====================================================================
 * ====================================================================
 *
 * Module: fcos.c
 * $Revision: 1.3 $
 * $Date: 1998/10/09 06:10:53 $
 * $Author: has $
 * $Source: /exdisk2/cvs/N64OS/Master/cvsmdev2/PR/libultra/monegi/gu/cosf.c,v $
 *
 * Revision history:
 *  09-Jun-93 - Original Version
 *
 * Description:	source code for fcos function
 *
 * ====================================================================
 * ====================================================================
 */

#pragma weak fcos = __cosf
#pragma weak cosf = __cosf
#define fcos __cosf

/* coefficients for polynomial approximation of cos on +/- pi/2 */

static const du P[] = {
    { 0x3ff00000, 0x00000000 }, { 0xbfc55554, 0xbc83656d }, { 0x3f8110ed, 0x3804c2a0 },
    { 0xbf29f6ff, 0xeea56814 }, { 0x3ec5dbdf, 0x0e314bfe },
};

static const du rpi = { 0x3fd45f30, 0x6dc9c883 };

static const du pihi = { 0x400921fb, 0x50000000 };

static const du pilo = { 0x3e6110b4, 0x611a6263 };

static const fu zero = { 0x00000000 };

/* ====================================================================
 *
 * FunctionName		fcos
 *
 * Description		computes cosine of arg
 *
 * ====================================================================
 */

#ifdef TARGET_PSP
#define PSP_SINGLE_TRIG_LIMIT 1048576.0f

static float psp_fcos_wide(float x);

// doubles run in software so keep the usual range in single precision
float fcos(float x) {
    float turns, square, polynomial;
    int halfTurns;

    if (x < 0.0f) {
        x = -x;
    }
    if (!(x <= PSP_SINGLE_TRIG_LIMIT)) {
        return psp_fcos_wide(x);
    }

    halfTurns = (int) (x * 0.31830988618379067f + 1.0f);
    turns = (float) halfTurns - 0.5f;
    // exact to 8192 radians and within the input spacing beyond that
    x = (x - turns * 3.1416015625f) + turns * 8.90891020676154e-6f;
    square = x * x;
    polynomial = (((2.6057806e-6f * square - 1.9809603e-4f) * square + 8.3330662e-3f) * square) - 1.6666660e-1f;
    x += (x * square) * polynomial;
    return (halfTurns & 1) ? -x : x;
}

static float __attribute__((noinline)) psp_fcos_wide(float x) {
#else
float fcos(float x) {
#endif
#ifdef TARGET_PSP
    float absx;
    double dx;
    double xsq;
    double poly;
    double dn;
    int n;
    double result;
    int ix;
    int xpt;

    ix = *(int*) &x;
    xpt = (ix >> 22);
    xpt &= 0x1ff;

    if (xpt < 0x136) {
        absx = ABS(x);
        dx = absx;
        dn = dx * 0.31830988618379067154 + 0.5;
        n = ROUND(dn);
        dn = n;
        dn -= 0.5;
        dx = dx - dn * 3.14159262180328369141;
        dx = dx - dn * 3.17865095470563966824e-8;
        xsq = dx * dx;
        poly = (((2.605780637968037e-6 * xsq - 1.980960290193795e-4) * xsq + 8.333066246082155e-3) * xsq) -
               1.6666659550427756e-1;
        result = dx + (dx * xsq) * poly;

        if ((n & 1) == 0) {
            return (float) result;
        }

        return -(float) result;
    }

    if (x != x) {
        x;
    }

    return zero.f;
#else
    float absx;
    double dx, xsq, poly;
    double dn;
    int n;
    double result;
    int ix, xpt;

    ix = *(int*) &x;
    xpt = (ix >> 22);
    xpt &= 0x1ff;

    /* xpt is exponent(x) + 1 bit of mantissa */

    if (xpt < 0x136) {
        /* |x| < 2^28 */

        /* use the standard algorithm from Cody and Waite, doing
           the computations in double precision
        */

        absx = ABS(x);

        dx = absx;

        dn = dx * rpi.d + 0.5;
        n = ROUND(dn);
        dn = n;

        dn -= 0.5;

        dx = dx - dn * pihi.d;
        dx = dx - dn * pilo.d; /* dx = x - (n - 0.5)*pi */

        xsq = dx * dx;

        poly = ((P[4].d * xsq + P[3].d) * xsq + P[2].d) * xsq + P[1].d;

        result = dx + (dx * xsq) * poly;

        /* negate result if n is odd */

        if ((n & 1) == 0) {
            return ((float) result);
        }

        return (-(float) result);
    }

    if (x != x) {
        /* x is a NaN; return a quiet NaN */

#ifdef _IP_NAN_SETS_ERRNO

        *__errnoaddr = EDOM;
#endif

        return x;
    }

    /* just give up and return 0.0 */

    return (zero.f);
#endif
}
