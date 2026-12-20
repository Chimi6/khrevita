typedef char Check[sizeof(long long) == 4 ? 1 : -1];

int Layout(void) {
    return sizeof(Check);
}
