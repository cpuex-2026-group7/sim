#pragma once

#include <string>
#include "reg.h"
#include "mem.h"
#include "branch.h"
#include "inst_stats.h"
#include "timing.h"
#include <memory>

class Core {
    public:
        // var
        Reg reg;
        Mem mem;
        FILE* trace;
        bool cache_stats = false;
        bool branch_stats = false;
        bool inst_stats = false;
        BranchPredictor bp;
        InstStats ist;
        std::unique_ptr<Timing> timing;
        bool timing_stats = false;

        // init
        Core(std::string &trace_path, std::string &in_path, std::string &out_path);

        // main
        void init_trace(std::string &trace_path);
        void load_exec(std::string &path);
        void run();
        void boot();
        void load_input();
};