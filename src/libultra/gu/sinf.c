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
 * Module: fsin.c
 * $Revision: 1.3 $
 * $Date: 1998/10/09 06:14:51 $
 * $Author: has $
 * $Source: /exdisk2/cvs/N64OS/Master/cvsmdev2/PR/libultra/monegi/gu/sinf.c,v $
 *
 * Revision history:
 *  09-Jun-93 - Original Version
 *
 * Description:	source code for fsin function
 *
 * ====================================================================
 * ====================================================================
 */

#pragma weak fsin = __sinf
#pragma weak sinf = __sinf
#define fsin __sinf

/* coefficients for polynomial approximation of sin on +/- pi/2 */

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
 * FunctionName		fsin
 *
 * Description		computes sine of arg
 *
 * ====================================================================
 */

#ifdef TARGET_PSP
#define PSP_SINGLE_TRIG_LIMIT 1048576.0f

static float psp_fsin_wide(float x);

// doubles run in software so keep the usual range in single precision
float fsin(float x) {
    float turns, square, polynomial;
    int halfTurns;

    if (!(x >= -PSP_SINGLE_TRIG_LIMIT && x <= PSP_SINGLE_TRIG_LIMIT)) {
        return psp_fsin_wide(x);
    }
    if (x >= -0x1p-12f && x <= 0x1p-12f) {
        return x;
    }

    turns = x * 0.31830988618379067f;
    halfTurns = (int) (turns + (turns < 0.0f ? -0.5f : 0.5f));
    turns = (float) halfTurns;
    // exact to 8192 radians and within the input spacing beyond that
    x = (x - turns * 3.1416015625f) + turns * 8.90891020676154e-6f;
    square = x * x;
    polynomial = (((2.6057806e-6f * square - 1.9809603e-4f) * square + 8.3330662e-3f) * square) - 1.6666660e-1f;
    x += (x * square) * polynomial;
    return (halfTurns & 1) ? -x : x;
}

static float __attribute__((noinline)) psp_fsin_wide(float x) {
#else
float fsin(float x) {
#endif
#ifdef TARGET_PSP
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

    if (xpt < 0xff) {
        dx = x;

        if (xpt >= 0xe6) {
            xsq = dx * dx;
            poly = (((2.605780637968037e-6 * xsq - 1.980960290193795e-4) * xsq + 8.333066246082155e-3) * xsq) -
                   1.6666659550427756e-1;
            result = dx + (dx * xsq) * poly;
            return (float) result;
        }

        return x;
    }

    if (xpt < 0x136) {
        dx = x;
        dn = dx * 0.31830988618379067154;
        n = ROUND(dn);
        dn = n;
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
        return x;
    }

    return zero.f;
#else
    double dx, xsq, poly;
    double dn;
    int n;
    double result;
    int ix, xpt;

    ix = *(int*) &x;
    xpt = (ix >> 22);
    xpt &= 0x1ff;

    /* xpt is exponent(x) + 1 bit of mantissa */

    if (xpt < 0xff) {
        /* |x| < 1.5 */

        dx = x;

        if (xpt >= 0xe6) {
            /* |x| >= 2^(-12) */

            /* compute sin(x) with a standard polynomial approximation */

            xsq = dx * dx;

            poly = ((P[4].d * xsq + P[3].d) * xsq + P[2].d) * xsq + P[1].d;

            result = dx + (dx * xsq) * poly;

            return ((float) result);
        }

        return (x);
    }

    if (xpt < 0x136) {
        /* |x| < 2^28 */

        dx = x;

        /*  reduce argument to +/- pi/2  */

        dn = dx * rpi.d;

        n = ROUND(dn);
        dn = n;

        dx = dx - dn * pihi.d;
        dx = dx - dn * pilo.d; /* dx = x - n*pi */

        /* compute sin(dx) as before, negating result if n is odd
         */

        xsq = dx * dx;

        poly = ((P[4].d * xsq + P[3].d) * xsq + P[2].d) * xsq + P[1].d;

        result = dx + (dx * xsq) * poly;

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
