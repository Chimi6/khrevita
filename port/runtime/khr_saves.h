/* Backups of the save (runtime/khr_saves.c). Our own code. */
#ifndef KHR_SAVES_H
#define KHR_SAVES_H

enum { KHR_SAVES = 8 }; /* how many are kept */

/* The save as it is (`size` bytes at `data`) kept beside the file `save`, unless it is blank or the last one kept; 1 when it was. */
int khr_saves_keep(const char *save, const void *data, unsigned int size);
/* The folder read again: how many there are. */
int khr_saves_look(const char *save);
int khr_saves_count(void);
/* The i-th, the newest first: "Dec 24, 11:20". */
const char *khr_saves_title(int i);
/* The file `save` becomes the i-th again, `now` (what it was) being kept first; 1 when it worked. The game must start again. */
int khr_saves_restore(const char *save, int i, const void *now, unsigned int size);

/* The game's own save (runtime/khr_backup.c): the same three, for the settings menu. */
int khr_backup_look(void);
int khr_backup_go_back(int i);

#endif
