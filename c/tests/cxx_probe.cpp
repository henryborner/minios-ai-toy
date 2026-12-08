// C++ global-constructor probe.  main() returns PASS only if the kernel/
// runtime called the .init_array entry before main.
extern "C" {
static void probe_write(const char *s, unsigned int n) {
    __asm__ __volatile__("int $0x80"
                         :
                         : "a"(28u), "b"(1u), "c"(s), "d"(n)
                         : "memory");
}
}

static volatile int cxx_value;

struct CxxInit {
    CxxInit() { cxx_value = 42; }
};

static CxxInit cxx_init;

extern "C" int main() {
    if (cxx_value == 42)
        probe_write("CXX PASS\n", 9);
    else
        probe_write("CXX FAIL\n", 9);
    return 0;
}
