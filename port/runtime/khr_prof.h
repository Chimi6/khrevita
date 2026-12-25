/* Frame cost counters for on-device measurement (KHR_PROF=1): host time spent waiting for
 * VBlank, drawing the 3D, composing the 2D engines, presenting and making the in-between 3D picture
 * (60 fps), per displayed frame, printed
 * every 5 seconds with the rest ("logic": the game's code and the runtime). */
#ifndef KHR_PROF_H
#define KHR_PROF_H

enum {
    KHR_PROF_WAIT, KHR_PROF_3D, KHR_PROF_2D, KHR_PROF_PRESENT, KHR_PROF_INTERP,
    KHR_PROF_SYNC, /* the VBlank's VRAM and GX bookkeeping */
    KHR_PROF_IDLE, /* the render thread waiting for the game's next frame (render/khr_display.c) */
    KHR_PROF_INPUTS, /* the render thread taking the frame's memory while the game waits (2D upload, 3D textures, list) */
    KHR_PROF_HANDOFF, /* the game's thread waiting for the render thread (a free slot, then the inputs taken) */
    KHR_PROF_AHEAD, /* the helper thread: the 3D made ready ahead (render/khr_display.c) */
    KHR_PROF_GEOMETRY, /* the geometry engine's thread at work (gfx/g3d_queue.h), what else ran on its core meanwhile included */
    KHR_PROF_GEOMETRY_WAIT, /* the game's thread waiting for it */
    KHR_PROF_NESTED, /* from here: parts of the ones above, not added to them again */
    KHR_PROF_UPLOAD = KHR_PROF_NESTED, /* of the 2D: VRAM and palettes compared and sent to the GPU */
    KHR_PROF_SPRITES, /* of the 2D: the OBJ list built and drawn */
    KHR_PROF_2D_LAYERS, /* of the 2D: the BG layers drawn (with KHR_PROF_GPU, the GPU's time too, as the next two) */
    KHR_PROF_2D_A, /* of the 2D: engine A's screen composed */
    KHR_PROF_2D_B, /* of the 2D: engine B's */
    KHR_PROF_COMPARE, /* of the upload: finding the changed VRAM and palette bytes */
    KHR_PROF_TEXTURES, /* of the 3D: textures checked, decoded and sent */
    KHR_PROF_VERTICES, /* of the 3D: the vertices made (fans and bands) */
    KHR_PROF_SUBMIT, /* of the 3D: the vertices sent and the batches drawn (GL calls) */
    KHR_PROF_SWAP, /* of presenting: the buffer swap (where the CPU waits for the GPU) */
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
    KHR_COUNT_POLLS,      /* interrupt delivery points the game reached (khr_irq_poll: spins show here) */
    KHR_COUNT_SKIPPED,    /* VBlanks not drawn: the render thread was still busy (total in the window) */
    KHR_COUNT_BETWEEN,    /* frames drawn from an in-between 3D list (total in the window) */
    KHR_COUNT_LISTS,      /* 3D lists the game finished (its own frames, 30 a second at full speed; total) */
    KHR_COUNT_MOVED,      /* KHR_TRACE_MOTION: 3D pictures that differ from the one shown before (total) */
    KHR_COUNT_KEPT,       /* frames with nothing new on the screen, not presented (total) */
    KHR_COUNT_POLYS,      /* 3D polygons drawn */
    KHR_COUNT_BATCHES,    /* 3D draw calls */
    /* Dots drawn by the 2D and the picture put together from it, in thousands a frame (what it costs the GPU): */
    KHR_COUNT_LAYER_KPX,  /* layers and sprites from the DS's memory (the dearest) */
    KHR_COUNT_COMPOSE_KPX, /* screens and parts composed in full */
    KHR_COUNT_FLAT_KPX,   /* parts composed the short way */
    KHR_COUNT_GROUND_KPX, /* grounds by themselves */
    KHR_COUNT_LAID_KPX,   /* laid on the picture, opaque */
    KHR_COUNT_BLENDED_KPX, /* ... and see-through */
    KHR_COUNT_GROUNDS,    /* grounds found among those kept (total) */
    KHR_COUNT_N
};

int khr_prof_on(void);
void khr_prof_count(int what, unsigned long n);
unsigned long long khr_prof_counted(int what); /* since the last report (KHR_PROF) or ever */
void khr_prof_begin(int what);
void khr_prof_end(int what);
/* VBlank ticks delivered (several at once when the host falls behind). */
void khr_prof_ticks(unsigned long count);
/* One displayed frame done; reports when the window is full. */
void khr_prof_frame(void);
/* With a render thread the parts run on two threads: the report then gives the game thread's own work
 * per VBlank ("game": what is left of the wall time after waiting for VBlank and for the render thread). */
void khr_prof_threaded(int on);
/* Called after each report (the host adds its memory figures). */
void khr_prof_report_hook(void (*fn)(void));
/* The report's text handed to the host instead of written at once (and the hook not called): the host writes
 * it, and its own figures, where that does not hold up the frame. */
void khr_prof_report_writer(void (*fn)(const char *text));

/* A line for the report while no frame is drawn (the settings menu open), with the host's figures. */
void khr_prof_note(const char *text);

/* A line of the sound's own counts added to each report (runtime/khr_sound.c). */
void khr_prof_sound_line(void (*fn)(char *line, unsigned int size));

#endif
