/*----------------------------------------------------------------------------/
/ AirRadar vendored copy -- read this first.
/
/ Source: LovyanGFX 1.2.25, src/lgfx/utility/lgfx_tjpgd.{c,h}
/   lgfx_tjpgd.c sha256 3b2dbd5b3aa0135b3af9557fab936f3acc0873cc638d35111510487ea393bd4a
/   lgfx_tjpgd.h sha256 c2d5c8d281136ce1b01946c83e6099301560a0295d80902d1be6727692943e7b
/ which is ChaN's TJpgDec R0.01c as modified by lovyan03 (notices below,
/ kept as the licence requires; see THIRD-PARTY-NOTICES.md).
/
/ Why a copy and not the library's own: the library folder is shared and is
/ not ours to change, and this decoder parses base-map tiles fetched over TLS
/ that verifies no certificate -- untrusted input. Its bugs have to be
/ fixable here. (The ESP32-S3 ROM also carries a TJpgDec; a ROM decoder can
/ never be patched at all, which is why it was not used.)
/
/ Changes, each marked "AirRadar patch N" where it is made. Tests:
/ tests/host/test_tile_decode.cpp and test_tile_fuzz.cpp, red against the
/ rename-only copy.
/   0. Renamed lgfx_jd_* -> ar_jd_*, lgfxJdec -> arJdec, the header guard and
/      include, so this copy and LovyanGFX's can link into one image.
/   1. mcu_load: an AC zero run that moves the coefficient index past 63 is a
/      format error. Stock code indexed the 64-entry zig-zag table with up to
/      78 and stored a coefficient up to 1 KB past the IDCT buffer.
/   2. JD_BAYER 0: no ordered dither. A flat tile decodes flat (open water
/      must, for logic/tile_guard), and a tile decodes to the same pixels the
/      preview tool and the tests compute.
/   3. bitext/huffext: with no bits pending, do not read the current byte.
/      When the scan starts on a 512-byte boundary of the input buffer the
/      read pointer is one byte BEFORE it -- before the caller's pool.
/   4. create_qt_tbl: a DQT that is not a whole number of 65-byte tables is a
/      format error. Stock code read on as phantom tables until the pool ran
/      out or a stale byte happened to be a bad id.
/   5. create_huffman_tbl: a table header or symbol list longer than what is
/      left of the segment is a format error (stock code copied past it and
/      parsed on with a negative remaining length).
/   6. mcu_load: a DC category above 11 is a format error. It is a bit count:
/      bitext(n) and 1 << (n - 1) with n up to 255 are undefined behaviour.
/   7. prepare clears the decoder object. Stock code left the table pointers
/      as found (the clearing was commented out), so a missing table passed
/      the SOS check on a reused or stack-garbage object.
/   8. Defined arithmetic in the de-quantiser and IDCT: 64-bit products,
/      coefficients bounded at 2^18, the DC predictor at 2^20, 64-bit IDCT
/      intermediates, outputs clamped to int16 (see ar_tjpgd.c).
/   9. mcu_output: memmove, not memcpy, for the overlapping partial-MCU
/      squeeze (see ar_tjpgd.c).
/ Reviewed and left alone: huffext reads one byte past a 16-byte count table
/ before its end test -- always the next pool allocation, never past the pool.
/ logic/jpeg_check rejects everything 4-6 guard against (and the AC sizes
/ above 10 that 8 also bounds) and everything 9 guards against before this
/ code runs; 1, 3, 7 and 8 are reachable through a file it accepts. Every patch holds on its own.
/----------------------------------------------------------------------------*/
/*----------------------------------------------------------------------------/
/ TJpgDec - Tiny JPEG Decompressor include file               (C)ChaN, 2019
/-----------------------------------------------------------------------------/
/ original source is here : http://elm-chan.org/fsw/tjpgd/00index.html
/
/ Modified for LGFX  by lovyan03, 2020
/ add support grayscale jpeg
/ add bayer pattern
/ tweak for 32bit processor
/----------------------------------------------------------------------------*/
#ifndef AR_TJPGD_H
#define AR_TJPGD_H
/*---------------------------------------------------------------------------*/
/* System Configurations */

#define	JD_SZBUF		512	/* Size of stream input buffer */
#define JD_FORMAT		0	/* Output pixel format 0:RGB888 (3 BYTE/pix), 1:RGB565 (1 WORD/pix) */
#define	JD_USE_SCALE	1	/* Use descaling feature for output */
#define JD_TBLCLIP		0	/* Use table for saturation (might be a bit faster but increases 1K bytes of code size) */
#define JD_BAYER		0	/* Use bayer pattern table -- AirRadar patch 2: off */

/*---------------------------------------------------------------------------*/

#ifdef __cplusplus
extern "C" {
#endif

#if __has_include (<stdint.h>)
 #include <stdint.h>
#elif defined(_WIN32)	/* Main development platform */
 typedef unsigned char	uint8_t;
 typedef unsigned short	uint16_t;
 typedef short			int16_t;
 typedef unsigned long	uint32_t;
 typedef long			int32_t;
#endif

/* Error code */
typedef enum {
	JDR_OK = 0,	/* 0: Succeeded */
	JDR_INTR,	/* 1: Interrupted by output function */	
	JDR_INP,	/* 2: Device error or wrong termination of input stream */
	JDR_MEM1,	/* 3: Insufficient memory pool for the image */
	JDR_MEM2,	/* 4: Insufficient stream input buffer */
	JDR_PAR,	/* 5: Parameter error */
	JDR_FMT1,	/* 6: Data format error (may be damaged data) */
	JDR_FMT2,	/* 7: Right format but not supported */
	JDR_FMT3	/* 8: Not supported JPEG standard */
} JRESULT;



/* Rectangular structure */
typedef struct {
	uint32_t left, right, top, bottom;
} JRECT;



/* Decompressor object structure */
typedef struct arJdec arJdec;
struct arJdec {
	uint8_t* dptr;				/* Current data read ptr */
	uint8_t* dpend;				/* data end ptr */
	uint8_t* inbuf;				/* Bit stream input buffer */
	uint8_t dbit;			/* Current bit in the current read byte */
	uint8_t scale;			/* Output scaling ratio */
	uint8_t msx, msy;		/* MCU size in unit of block (width, height) */
	uint8_t qtid[3];		/* Quantization table ID of each component */
	int32_t dcv[3];				/* Previous DC element of each component */
	uint16_t nrst;				/* Restart inverval */
	uint16_t width, height;/* Size of the input image (pixel) */
	uint8_t* huffbits[2][2];	/* Huffman bit distribution tables [id][dcac] */
	uint16_t* huffcode[2][2];	/* Huffman code word tables [id][dcac] */
	uint8_t* huffdata[2][2];	/* Huffman decoded data tables [id][dcac] */
	int32_t* qttbl[4];			/* Dequantizer tables [id] */
	void* workbuf;				/* Working buffer for IDCT and RGB output */
	int16_t* mcubuf;			/* Working buffer for the MCU */
	uint8_t* pool;				/* Pointer to available memory pool */
	uint16_t sz_pool;			/* Size of momory pool (bytes available) */
	uint32_t (*infunc)(void*, uint8_t*, uint32_t);/* Pointer to jpeg stream input function */
	void* device;				/* Pointer to I/O device identifiler for the session */
	uint8_t comps_in_frame;		/* 1=Y(grayscale)  3=YCrCb */
};



/* TJpgDec API functions */
JRESULT ar_jd_prepare (arJdec*, uint32_t(*)(void*,uint8_t*,uint32_t), void*, uint_fast16_t, void*);
JRESULT ar_jd_decomp (arJdec*, uint32_t(*)(void*,void*,JRECT*), uint_fast8_t);


#ifdef __cplusplus
}
#endif

#endif /* _TJPGDEC */
