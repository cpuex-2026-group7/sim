#include <string>
#include <getopt.h>
#include "core.h"

using namespace std;

int main(int argc, char *argv[]){
    // define args
    static const option opts[] = {
        {"trace", required_argument, nullptr, 't'},
        {"in", required_argument, nullptr, 'i'},    
        {"out", required_argument, nullptr, 'o'},
        {"boot", no_argument, nullptr, 'b'},
        {"cache-stats", no_argument, nullptr, 'c'},
        {"cache-ways", required_argument, nullptr, 'w'},
        {"cache-sets", required_argument, nullptr, 's'},
        {"cache-line", required_argument, nullptr, 'l'},
        {"branch-stats", no_argument, nullptr, 'p'},
        {"inst-stats", no_argument, nullptr, 'u'},
        {"timing", no_argument, nullptr, 'T'},
        {"timing-log", required_argument, nullptr, 'L'},
        {"dram-latency", required_argument, nullptr, 'D'},
        {nullptr, 0, nullptr, 0}
    };

    // parse args
    string trace_path = "";
    string in_path = "";
    string out_path = "";
    bool boot = false;
    bool cache_stats = false;
    bool branch_stats = false;
    bool inst_stats = false;
    DCache::Config cc;
    bool timing = false;
    string timing_log = "";
    TimingConfig tc;
    int opt;
    while ((opt = getopt_long(argc, argv,"t:i:o:bcpuw:s:l:", opts, nullptr)) != -1) {
        switch (opt) {
            case 't': trace_path = optarg; break;
            case 'i': in_path = optarg; break;
            case 'o': out_path = optarg; break;
            case 'b': boot = true; break;
            case 'c': cache_stats = true; break;
            case 'p': branch_stats = true; break;
            case 'u': inst_stats = true; break;
            case 'T': timing = true; break;
            case 'L': timing = true; timing_log = optarg; break;
            case 'D': tc.dram_latency = strtoul(optarg, nullptr, 0); break;
            case 'w': cc.ways = strtoul(optarg, nullptr, 0); break;
            case 's': cc.sets = strtoul(optarg, nullptr, 0); break;
            case 'l': cc.line_words = strtoul(optarg, nullptr, 0); break;
            default: fprintf(stderr, "Usage: %s <path_to_binary> [--trace <path>] [--in <path>] [--out <path>] [--boot] [--cache-stats] [--branch-stats] [--inst-stats] [--cache-ways N] [--cache-sets N] [--cache-line WORDS] [--timing] [--timing-log <path>] [--dram-latency N]\n", argv[0]); return 1;
        }
    }
    int n_args = argc - optind;
    if (n_args != (boot ? 0 : 1)){ fprintf(stderr, "Usage: %s <path_to_binary> [--trace <path>] [--in <path>] [--out <path>] [--boot] [--cache-stats] [--branch-stats] [--inst-stats] [--cache-ways N] [--cache-sets N] [--cache-line WORDS] [--timing] [--timing-log <path>] [--dram-latency N]\n", argv[0]); return 1; }
    string path = boot ? "" : argv[optind];

    // start
    Core core = Core(trace_path, in_path, out_path);
    if (boot){
        core.boot();
    } else {
        core.load_exec(path);
        core.load_input();
    }
    core.cache_stats = cache_stats;
    core.branch_stats = branch_stats;
    core.inst_stats = inst_stats;
    core.timing_stats = timing;
    if (timing || cache_stats){ // D$ belongs to the timing model
        tc.dcache = cc;
        core.timing = make_unique<Timing>(tc);
        if (!timing_log.empty()){
            FILE *f = fopen(timing_log.c_str(), "w");
            if (!f){ fprintf(stderr, "Failed to open the timing log\n"); return 1; }
            core.timing->set_log(f);
        }
    }
    core.run();
    return 0;
}