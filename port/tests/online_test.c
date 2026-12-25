/* Tag Mode online's settings (runtime/khr_online.c, with the real settings file and khr_post.c, on a network where nobody answers): the servers' keys
 * that are remembered, a server that is another one, and a system without random numbers. */
#include "../runtime/khr_online.c"

#include <unistd.h>

static int failed, numbers = 1, packets;
#define CHECK(x) ((x) ? (void)0 : (void)(failed = 1, printf("online_test: line %d: %s\n", __LINE__, #x)))

struct KhrNet {
    int open;
} the_net;
KhrNet *khr_net_open(uint16_t port) { return (void)port, NULL; }
KhrNet *khr_net_open_far(void) { return &the_net; }
void khr_net_close(KhrNet *n) { (void)n; }
void khr_net_send(KhrNet *n, KhrNetAddress to, const void *data, unsigned int size) { (void)n, (void)to, (void)data, (void)size, packets++; }
void khr_net_broadcast(KhrNet *n, const void *data, unsigned int size) { (void)n, (void)data, (void)size; }
int khr_net_receive(KhrNet *n, void *data, unsigned int size, KhrNetAddress *from) { return (void)n, (void)data, (void)size, (void)from, 0; }
uint16_t khr_net_port(uint16_t port) { return port; }
void khr_net_lookup(const char *name) { (void)name; }
int khr_net_looked_up(uint32_t *ip) { return *ip = 0x0100000a, 1; }
int khr_net_random(void *out, unsigned int size)
{
    static uint8_t n;
    uint8_t *p = out;
    while (numbers && size--)
        *p++ = ++n;
    return numbers;
}
unsigned long khr_frame_number(void) { return 0; }
unsigned long long khr_host_counter(void) { return 0; }
unsigned long long khr_host_counter_hz(void) { return 1000000; }

/* Opens at an address; `proves`: the server there proves this key, NULL: nothing happens. Returns whether the game knew a key, and which. */
static int visit(const char *address, const uint8_t *proves, uint8_t knew[32])
{
    int known;
    CHECK(khr_online_set_server(address));
    khr_online_open();
    CHECK(khr_online_open_now());
    known = line.have_known;
    memcpy(knew, line.known, 32);
    if (proves && !known) {
        memcpy(line.known, proves, 32);
        line.have_known = line.met = 1;
    }
    khr_online_step(NULL);
    CHECK(!line.met);
    khr_online_close();
    return known;
}

int main(void)
{
    char file[] = "/tmp/khr_online_test_XXXXXX", address[32];
    uint8_t key[10][32], knew[32];
    int i, f = mkstemp(file);
    if (f < 0)
        return 1;
    close(f);
    khr_settings_load(file);
    for (i = 0; i < 10; i++)
        memset(key[i], i * 23 + 1, 32);
    khr_setting_set_int("tag_online", 1);
    khr_online_set_server("home.example");
    khr_online_set_password("correct horse");

    numbers = 0; /* no random numbers: no key is made up, nothing is sent, and it is said */
    khr_online_open();
    CHECK(!khr_online_open_now() && !*khr_setting("tag_key", "") && !packets && strstr(khr_online_status(), "random"));
    numbers = 1;
    khr_setting_set("tag_key", "00000000000000000000000000000000"); /* what a console that gave none would have left */
    khr_online_open();
    CHECK(khr_online_open_now() && strlen(khr_setting("tag_key", "")) == 32 && strspn(khr_setting("tag_key", ""), "0") < 32);
    khr_online_close();

    CHECK(!visit("home.example", key[0], knew)); /* the first meeting, then the same however it is written, and no other port or name */
    CHECK(visit("HOME.example:27260", NULL, knew) && !memcmp(knew, key[0], 32));
    CHECK(!visit("home.example:27261", NULL, knew) && !visit("other.example", key[1], knew));
    CHECK(visit("home.example", NULL, knew) && !memcmp(knew, key[0], 32));
    CHECK(visit("other.example", NULL, knew) && !memcmp(knew, key[1], 32));

    CHECK(!khr_online_is_another()); /* another server there: only the player can say that it is right, and only for that address */
    khr_online_accept();
    CHECK(visit("home.example", NULL, knew));
    line.trouble = KHR_POST_IS_ANOTHER;
    CHECK(khr_online_is_another() && strstr(khr_online_status(), "not the server"));
    khr_online_set_server("other.example");
    CHECK(!khr_online_is_another());
    khr_online_accept();
    CHECK(visit("other.example", NULL, knew) && !memcmp(knew, key[1], 32));
    CHECK(visit("home.example", NULL, knew));
    line.trouble = KHR_POST_IS_ANOTHER;
    khr_online_accept();
    CHECK(!khr_online_is_another() && !visit("home.example", key[2], knew));
    CHECK(visit("home.example", NULL, knew) && !memcmp(knew, key[2], 32));
    CHECK(visit("other.example", NULL, knew) && !memcmp(knew, key[1], 32));

    for (i = 3; i < 10; i++) { /* the ninth server puts out the first */
        snprintf(address, sizeof address, "10.0.0.%d:%d", i, 1000 + i);
        CHECK(!visit(address, key[i], knew));
    }
    for (i = 3; i < 10; i++) {
        snprintf(address, sizeof address, "10.0.0.%d:%d", i, 1000 + i);
        CHECK(visit(address, NULL, knew) && !memcmp(knew, key[i], 32));
    }
    CHECK(visit("home.example", NULL, knew) && !visit("other.example", NULL, knew));

    snprintf(address, sizeof address, "%.20s", khr_setting("tag_known1", "")); /* a damaged line is no first meeting */
    khr_setting_set("tag_known1", address);
    CHECK(visit("10.0.0.9:1009", NULL, knew) && memcmp(knew, key[9], 32));
    unlink(file);
    printf("online_test: %s\n", failed ? "FAILED" : "ok");
    return failed;
}
