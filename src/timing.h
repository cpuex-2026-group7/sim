#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <vector>

#include "dcache.h"
#include "inst.h"

// cycle count model of second_core
struct TimingConfig {
    // sizes
    int rob_rows = 32, ldq = 16, stq = 8, iq_i = 16, iq_mem = 16, iq_f = 8;
    int max_br = 8, pregs = 64, fetchq = 32;
    // latencies
    int lat_f_short = 1, lat_fadd = 2, lat_fdiv = 3;
    // D$ (request -> response)
    int dc_hit = 1, dc_miss = 4, dc_writeback = 1;
    int dram_latency = 0; // extra cycles per DRAM access
    // UART
    double clock_hz = 80e6;
    int baud = 115200;
    int tx_fifo = 1024;
    DCache::Config dcache;
};

template <class T> struct Ring {
    std::array<T, 64> v{};
    size_t n = 0, keep = 64;
    size_t size() const { return std::min(n, keep); }
    bool empty() const { return n == 0; }
    const T &operator[](size_t i) const { return v[(n - size() + i) & 63]; } // 0 = oldest
    T &back() { return v[(n - 1) & 63]; }
    void push_back(const T &x) { v[n++ & 63] = x; }
};

class Timing {
    public:
        explicit Timing(const TimingConfig &c);
        void step(const InstInfo &info);
        void set_log(FILE *f) { log = f; } // pc F D I W C
        void print_stats(FILE *out) const;
        void print_cache_stats(FILE *out) const;

    private:
        struct Op {
            InstInfo in;
            uint64_t f = 0;
            bool end_packet = false; // last of its fetch packet
        };

        // TODO: branch prediction (always correct for now)
        static bool predict_redirect(const InstInfo &in);

        void fetch(Op &op);
        void dispatch_group(Op *ops, int n, uint64_t latch);
        uint64_t resource_ready(const Op &op, uint64_t d);
        void execute(Op &op, uint64_t d, bool first_of_row);

        // issue port
        struct Port {
            std::array<uint64_t, 1 << 12> used{};
            bool free(uint64_t c) const { return used[c & 4095] != c + 1; }
            void take(uint64_t c) { used[c & 4095] = c + 1; }
            uint64_t take_from(uint64_t c) { while (!free(c)) c++; take(c); return c; }
        };
        Port port_i, port_mem, port_f1, port_f2, f2_blocked;

        TimingConfig cfg;
        DCache dcache;
        FILE *log = nullptr;

        // fetch
        uint64_t packet_f = 1;
        int packet_n = 0;
        bool packet_closed = true, packet_redirect = false;
        Ring<uint64_t> latch_hist; // fetch queue pop times
        Ring<uint64_t> br_resolve;

        // dispatch
        Op pending;
        bool has_pending = false;
        uint64_t last_d = 0;

        // cycle at which each entry leaves
        Ring<uint64_t> rob, ldq, stq, iq[3], preg[2];
        std::array<uint64_t, 64> ready{}; // by register
        std::array<bool, 64> mapped{};
        int n_mapped[2] = {0, 0};

        // memory
        struct StoreRec { uint32_t addr; uint64_t data_issue, released; };
        Ring<StoreRec> stores;
        std::vector<std::pair<uint64_t, uint64_t>> dc_busy; // [request, response] that can still overlap
        uint64_t dc_find(uint64_t from, int len);
        uint64_t last_store_resp = 0;
        std::deque<uint64_t> tx_done; // bytes in the TX FIFO
        uint64_t tx_last = 0;

        // commit
        uint64_t last_c = 0;
        bool row_branch_popped = false;
        uint64_t row_branch_c = 0;
        uint64_t halt_cycle = 0;

        // stats
        uint64_t n_insts = 0, n_forward = 0, n_dc_miss = 0, n_uart = 0;
};
