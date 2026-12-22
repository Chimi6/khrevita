/* The port's own settings (khr_runtime.h): KEY=VALUE lines in a text file the host names (the Vita:
 * ux0:data/khrevita/settings.txt; Linux: $KHR_SETTINGS, else none and nothing is kept), read once at
 * start and written whole when one changes. Unknown keys are kept as they are, so newer builds can add
 * settings without older ones losing them (docs/port/layouts.md lists the keys). Our own code. */
#include "khr_runtime.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SETTINGS 128 /* the port's and one a mod ("mod:<folder>") */

static struct {
    char key[72], value[96];
} settings[MAX_SETTINGS];
static int count, loaded;
static char path[256];

void khr_settings_load(const char *file)
{
    char line[200];
    FILE *f;
    loaded = 1;
    if (!file || !*file)
        return;
    snprintf(path, sizeof path, "%s", file);
    if (!(f = fopen(path, "r")))
        return;
    while (fgets(line, sizeof line, f) && count < MAX_SETTINGS) {
        char *eq = strchr(line, '='), *end = line + strlen(line);
        while (end > line && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' '))
            *--end = 0;
        if (line[0] == '#' || !eq || eq == line)
            continue;
        *eq = 0;
        snprintf(settings[count].key, sizeof settings[count].key, "%.71s", line);
        snprintf(settings[count].value, sizeof settings[count].value, "%.95s", eq + 1);
        count++;
    }
    fclose(f);
    fprintf(stderr, "khrevita: settings: %d from %s\n", count, path);
}

/* KHR_SET_<KEY>=<value> (the key in capitals) in the environment wins over the file (play-test scripts' "# env" lines). */
const char *khr_setting(const char *key, const char *otherwise)
{
    int i;
    char name[88];
    const char *env;
    snprintf(name, sizeof name, "KHR_SET_%s", key);
    for (i = 8; name[i]; i++)
        name[i] = (char)toupper((unsigned char)name[i]);
    if ((env = getenv(name)) != NULL)
        return env;
    if (!loaded)
        khr_settings_load(getenv("KHR_SETTINGS"));
    for (i = 0; i < count; i++)
        if (!strcmp(settings[i].key, key))
            return settings[i].value;
    return otherwise;
}

int khr_setting_int(const char *key, int otherwise)
{
    const char *v = khr_setting(key, NULL);
    return v && *v ? atoi(v) : otherwise;
}

void khr_setting_set(const char *key, const char *value)
{
    FILE *f;
    int i;
    if (!loaded)
        khr_settings_load(getenv("KHR_SETTINGS"));
    for (i = 0; i < count && strcmp(settings[i].key, key); i++)
        ;
    if (i == count) {
        if (count == MAX_SETTINGS)
            return;
        count++;
        snprintf(settings[i].key, sizeof settings[i].key, "%.71s", key);
    }
    snprintf(settings[i].value, sizeof settings[i].value, "%.95s", value);
    if (!path[0] || !(f = fopen(path, "w")))
        return;
    fprintf(f, "# khReVita settings (docs/port/layouts.md); written by the app\n");
    for (i = 0; i < count; i++)
        fprintf(f, "%s=%s\n", settings[i].key, settings[i].value);
    fclose(f);
}

void khr_setting_set_int(const char *key, int value)
{
    char v[16];
    snprintf(v, sizeof v, "%d", value);
    khr_setting_set(key, v);
}
