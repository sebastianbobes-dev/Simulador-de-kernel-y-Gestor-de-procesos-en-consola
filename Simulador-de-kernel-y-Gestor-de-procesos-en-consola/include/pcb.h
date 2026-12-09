#ifndef PCB_H
#define PCB_H

#include <string>

enum class ProcessState {
    New,
    Ready,
    Running,
    Terminated
};

struct PCB {
    int pid;
    std::string name;
    ProcessState state;
    int priority;

    //timempos simulados
    int arrival_time;
    int burst_time;
    int remaining_burst;

    //metricas de rendimiento
    int waiting_time;
    int turnaround_time;
    int response_time;
    bool has_started;

    PCB(int id, const std::string& n, int burst, int prio = 3, int arrival = 0);
};

#endif
