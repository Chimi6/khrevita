/* Frame cost counters for on-device measurement (KHR_PROF=1): host time spent waiting for
 * VBlank, drawing the 3D, composing the 2D engines, presenting and making the in-between 3D picture
 * (60 fps), per displayed frame, printed
 * every 5 seconds with the rest ("logic": the game's code and the runtime). */
#ifndef KHR_PROF_H
#define KHR_PROF_H

enum {
    KHR_PROF_WAIT, KHR_PROF_3D, KHR_PROF_2D, KHR_PROF_PRESENT, KHR_PROF_INTERP,
    KHR_PROF_SYNC, /* the VBlank's VRAM and GX bookkeeping */
    KHR_PROF_NESTED, /* from here: parts of the ones above, not added to them again */
    KHR_PROF_UPLOAD = KHR_PROF_NESTED, /* of the 2D: VRAM and palettes compared and sent to the GPU */
    KHR_PROF_SPRITES, /* of the 2D: the OBJ list built and drawn */
    KHR_PROF_COMPARE, /* of the upload: finding the changed VRAM and palette bytes */
    KHR_PROF_TEXTURES, /* of the 3D: textures checked, decoded and sent */
    KHR_PROF_VERTICES, /* of the 3D: the vertices made (fans and bands) */
    KHR_PROF_FINISH, /* of the interpolation: the in-between list clipped and put in drawing order */
    KHR_PROF_N
};

/* Quantities per displayed frame, reported beside the times. */
enum {
    KHR_COUNT_UPLOAD_KIB, /* 2D memory sent to the GPU (counted in bytes) */
    KHR_COUNT_VERTS,      /* 3D vertices drawn */
    KHR_COUNT_BANDED,     /* 3D polygons drawn in bands */
    KHR_COUNT_TEXHASH_KIB, /* 3D texture bytes checked for changes (counted in bytes) */
    KHR_COUNT_COMPARED_KIB, /* 2D memory compared with the GPU's copy (counted in bytes) */
    KHR_COUNT_UNMARKED,   /* 2D memory granules found changed with no write seen */
    KHR_COUNT_PASSES,     /* 2D layer passes drawn (BG and OBJ) */
    KHR_COUNT_COMPOSED,   /* 2D screens composed */
    KHR_COUNT_N
};

int khr_prof_on(void);
void khr_prof_count(int what, unsigned long n);
void khr_prof_begin(int what);
void khr_prof_end(int what);
/* VBlank ticks delivered (several at once when the host falls behind). */
void khr_prof_ticks(unsigned long count);
/* One displayed frame done; reports when the window is full. */
void khr_prof_frame(void);
/* Called after each report (the host adds its memory figures). */
void khr_prof_report_hook(void (*fn)(void));

#endif
