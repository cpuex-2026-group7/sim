#include <algorithm>
#include <cassert>

#include "timing.h"
#include "mem.h"

using std::max;

namespace {
    bool is_cond_branch(Uop u) {
        return u == Uop::BEQ || u == Uop::BNE || u == Uop::BLT || u == Uop::BGE ||
            u == Uop::FBEQ || u == Uop::FBNE || u == Uop::FBLT || u == Uop::FBGE;
    }
    // uses a branch tag (JAL does not)
    bool is_tagged_branch(Uop u) { return is_cond_branch(u) || u == Uop::JALR; }

    enum class Unit { I, MEM, F1, F2, NONE };
    Unit unit_of(Uop u) {
        switch (u) {
            case Uop::BEQ: case Uop::BNE: case Uop::BLT: case Uop::BGE: case Uop::JAL: case Uop::JALR:
            case Uop::SRA: case Uop::ADDI: case Uop::ADD: case Uop::SUB: return Unit::I;
            case Uop::LOAD: case Uop::STORE: return Unit::MEM;
            case Uop::FBEQ: case Uop::FBNE: case Uop::FBLT: case Uop::FBGE: case Uop::FLI: case Uop::FLHI:
            case Uop::FCSIGN: case Uop::FMUL: case Uop::FTOI: return Unit::F1;
            case Uop::ITOF: case Uop::FSQRT: case Uop::FADD: case Uop::FSUB: case Uop::FDIV: return Unit::F2;
            default: return Unit::NONE;
        }
    }
    int iq_of(Unit u) { return u == Unit::I ? 0 : u == Unit::MEM ? 1 : 2; }

    // first cycle >= d where q holds at most `limit` entries
    uint64_t wait_occupancy(const Ring<uint64_t> &q, uint64_t d, size_t limit) {
        while (true) {
            size_t held = 0;
            for (size_t i = 0; i < q.size(); i++) held += q[i] > d;
            if (held <= limit) return d;
            uint64_t next = UINT64_MAX;
            for (size_t i = 0; i < q.size(); i++) if (q[i] > d) next = std::min(next, q[i]);
            d = next;
        }
    }
    // same for queues released in order (q is ascending)
    uint64_t wait_in_order(const Ring<uint64_t> &q, uint64_t d, size_t limit) {
        return q.size() > limit ? max(d, q[q.size() - limit - 1]) : d;
    }
    void drop_old(std::deque<uint64_t> &q, size_t keep) { while (q.size() > keep) q.pop_front(); }
} // namespace

Timing::Timing(const TimingConfig &c) : cfg(c), dcache(c.dcache) {
    auto keep = [](auto &q, int n) { assert(n <= 64); q.keep = n; };
    keep(rob, cfg.rob_rows); keep(ldq, cfg.ldq); keep(stq, cfg.stq);
    keep(iq[0], cfg.iq_i); keep(iq[1], cfg.iq_mem); keep(iq[2], cfg.iq_f);
    keep(preg[0], cfg.pregs); keep(preg[1], cfg.pregs);
    keep(latch_hist, cfg.fetchq); keep(br_resolve, cfg.max_br); keep(stores, cfg.stq);
}

bool Timing::predict_redirect(const InstInfo &in) {
    return in.next_pc != in.pc + 1;
}

void Timing::fetch(Op &op) {
    const int tagged = is_tagged_branch(op.in.uop);
    if (packet_closed || packet_n == 2) {
        uint64_t f = packet_f + (packet_redirect ? 2 : 1);
        // fetch queue full
        if ((int)latch_hist.size() >= cfg.fetchq - 1) f = max(f, latch_hist[latch_hist.size() - (cfg.fetchq - 1)]);
        packet_f = f;
        packet_n = 0;
        packet_redirect = false;
    }
    if (tagged && (int)br_resolve.size() >= cfg.max_br) packet_f = max(packet_f, br_resolve[br_resolve.size() - cfg.max_br]);
    op.f = packet_f;
    packet_n++;
    const bool redirect = predict_redirect(op.in);
    packet_closed = redirect || packet_n == 2;
    packet_redirect = packet_redirect || redirect;
    op.end_packet = packet_closed;
}

void Timing::step(const InstInfo &info) {
    Op op;
    op.in = info;
    fetch(op);
    n_insts++;

    // up to 2 instructions that are in the fetch queue together
    if (has_pending) {
        const uint64_t latch = max(pending.f + 1, last_d);
        if (op.f + 1 <= latch) {
            Op g[2] = {pending, op};
            has_pending = false;
            dispatch_group(g, 2, latch);
            return;
        }
        dispatch_group(&pending, 1, latch);
        has_pending = false;
    }
    pending = op;
    has_pending = true;
    if (info.halt) {
        dispatch_group(&pending, 1, max(pending.f + 1, last_d));
        has_pending = false;
    }
}

uint64_t Timing::resource_ready(const Op &op, uint64_t d) {
    const Uop u = op.in.uop;
    const Unit unit = unit_of(u);
    if (unit != Unit::NONE) {
        const int q = iq_of(unit);
        const int size = q == 0 ? cfg.iq_i : q == 1 ? cfg.iq_mem : cfg.iq_f;
        d = wait_occupancy(iq[q], d, size - 2);
    }
    if (u == Uop::LOAD) d = wait_in_order(ldq, d, cfg.ldq - 2);
    if (u == Uop::STORE) d = wait_in_order(stq, d, cfg.stq - 2);
    // both free lists need 2 registers
    for (int t = 0; t < 2; t++) {
        const int limit = cfg.pregs - 1 - n_mapped[t] - 2;
        d = wait_in_order(preg[t], d, std::max(limit, 0));
    }
    return d;
}

void Timing::dispatch_group(Op *ops, int n, uint64_t latch) {
    uint64_t d = latch + 1;
    // ROB (one row stays empty)
    d = wait_in_order(rob, d, cfg.rob_rows - 2);
    for (int i = 0; i < n; i++) d = resource_ready(ops[i], d);
    last_d = d;
    for (int i = 0; i < n; i++) latch_hist.push_back(latch);
    row_branch_popped = false;
    for (int i = 0; i < n; i++) execute(ops[i], d, i == 0);
    rob.push_back(last_c + 1);
}

uint64_t Timing::dc_find(uint64_t from, int len) {
    // D$ handles one request at a time
    size_t i = 0;
    while (i < dc_busy.size() && dc_busy[i].second < last_d) i++;
    dc_busy.erase(dc_busy.begin(), dc_busy.begin() + i);
    for (i = 0; i < dc_busy.size() && from + len >= dc_busy[i].first; i++)
        from = max(from, dc_busy[i].second + 1);
    dc_busy.insert(dc_busy.begin() + i, {from, from + len});
    return from + len;
}

void Timing::execute(Op &op, uint64_t d, bool first_of_row) {
    const InstInfo &in = op.in;
    const Uop u = in.uop;
    const Unit unit = unit_of(u);
    auto src = [&](int r) -> uint64_t { return r < 0 ? 0 : ready[r]; };
    const uint64_t first = d + 2; // earliest issue
    uint64_t issue = d, wb = d, result = 0;

    // D$ latency
    auto cache = [&](bool write) {
        const uint64_t before = dcache.stats.writeback;
        if (dcache.access(in.addr, write)) return cfg.dc_hit;
        n_dc_miss++;
        const bool writeback = dcache.stats.writeback != before;
        return cfg.dc_miss + cfg.dram_latency + (writeback ? cfg.dc_writeback + cfg.dram_latency : 0);
    };

    if (u == Uop::STORE) {
        const uint64_t addr_ready = max(first, src(in.rs1));
        const uint64_t data_ready = max(first, src(in.rs2));
        // address and data issue separately unless ready together
        uint64_t a = port_mem.take_from(std::min(addr_ready, data_ready));
        uint64_t sta = a, std_ = a;
        if (data_ready > a) std_ = port_mem.take_from(data_ready);
        if (addr_ready > a) sta = port_mem.take_from(addr_ready);
        issue = max(sta, std_);
        wb = issue + 1;
        stores.push_back({in.addr, std_, UINT64_MAX});
    } else if (u == Uop::LOAD) {
        issue = port_mem.take_from(max(first, src(in.rs1)));
        const StoreRec *fwd = nullptr;
        for (size_t i = stores.size(); i-- > 0;)
            if (stores[i].addr == in.addr) { if (stores[i].released > issue + 3) fwd = &stores[i]; break; }
        if (fwd) { // forwarding
            n_forward++;
            wb = max(issue, fwd->data_issue) + 2;
        } else {
            const int len = cache(false);
            wb = dc_find(issue + 3, len) + 1;
        }
        result = wb + 2;
    } else if (unit != Unit::NONE) {
        uint64_t c = max({first, src(in.rs1), src(in.rs2)});
        Port &port = unit == Unit::I ? port_i : unit == Unit::F1 ? port_f1 : port_f2;
        const bool blockable = unit == Unit::F2 && u != Uop::FDIV;
        while (!port.free(c) || (blockable && !f2_blocked.free(c))) c++;
        port.take(c);
        issue = c;
        int lat = 1;
        if (u == Uop::ITOF || u == Uop::FADD || u == Uop::FSUB || u == Uop::FSQRT) lat = cfg.lat_fadd;
        else if (u == Uop::FDIV) { lat = cfg.lat_fdiv; f2_blocked.take(c + 1); }
        else if (unit == Unit::F1) lat = cfg.lat_f_short;
        wb = c + lat;
        result = wb;
    }
    if (in.rd >= 0) ready[in.rd] = result;

    // commit (in order, one row per cycle)
    uint64_t c = max(wb + 1, last_c);
    if (first_of_row && !rob.empty()) c = max(c, rob.back());
    // 2nd branch of a row waits for the next FTQ entry
    if (is_tagged_branch(u) && row_branch_popped) c = max(c, row_branch_c + 1);
    if (is_tagged_branch(u) && op.end_packet) { row_branch_popped = true; row_branch_c = c; }

    if (in.halt) {
        c = max({c, last_c + 1, last_store_resp ? last_store_resp + 3 : 0});
        halt_cycle = c;
    }
    last_c = c;

    // release entries
    if (unit != Unit::NONE) {
        const int q = iq_of(unit);
        iq[q].push_back(issue);
    }
    if (u == Uop::LOAD) ldq.push_back(c + 1);
    if (u == Uop::STORE) {
        const uint64_t request = c + 2;
        uint64_t resp;
        if (in.addr == Mem::uart_tx) {
            // waits while the TX FIFO is full
            const uint64_t byte_cycles = (uint64_t)(cfg.clock_hz * 10 / cfg.baud);
            resp = max(request, last_store_resp + 1) + 1;
            if ((int)tx_done.size() >= cfg.tx_fifo) resp = max(resp, tx_done[tx_done.size() - cfg.tx_fifo]);
            tx_last = max(tx_last, resp) + byte_cycles;
            tx_done.push_back(tx_last);
            drop_old(tx_done, cfg.tx_fifo);
            n_uart++;
        } else {
            const int len = cache(true);
            resp = dc_find(max(request, last_store_resp + 1), len);
        }
        last_store_resp = resp;
        stores.back().released = resp + 2;
        stq.push_back(resp + 3); // seen by dispatch one cycle after the head moves
    }
    if (in.rd >= 0) {
        const int t = in.rd >= 32;
        preg[t].push_back(c + 1);
        if (!mapped[in.rd]) { mapped[in.rd] = true; n_mapped[t]++; }
    }
    if (is_tagged_branch(u)) br_resolve.push_back(wb + 1);

    if (log) fprintf(log, "%u %llu %llu %llu %llu %llu\n", in.pc, (unsigned long long)op.f, (unsigned long long)d,
                     (unsigned long long)issue, (unsigned long long)wb, (unsigned long long)c);
}

void Timing::print_cache_stats(FILE *out) const {
    dcache.print_stats(out);
    fprintf(out, "  forwarded from STQ (not a D$ access): %llu\n", (unsigned long long)n_forward);
}

void Timing::print_stats(FILE *out) const {
    const uint64_t uart_end = max<uint64_t>(halt_cycle, tx_last);
    fprintf(out, "=== Timing Model ===\n");
    fprintf(out, "NOTE: branch prediction is not modeled yet (always correct)\n");
    fprintf(out, "instructions: %llu, cycles: %llu, IPC: %.3f\n", (unsigned long long)n_insts,
            (unsigned long long)halt_cycle, halt_cycle ? (double)n_insts / halt_cycle : 0.0);
    fprintf(out, "core time: %.6f s, until last UART byte: %.6f s (%.0f MHz, %d baud, dram_latency=%d)\n",
            halt_cycle / cfg.clock_hz, uart_end / cfg.clock_hz, cfg.clock_hz / 1e6, cfg.baud, cfg.dram_latency);
    fprintf(out, "load forwarding: %llu, D$ miss: %llu, UART bytes: %llu\n", (unsigned long long)n_forward,
            (unsigned long long)n_dc_miss, (unsigned long long)n_uart);
}
