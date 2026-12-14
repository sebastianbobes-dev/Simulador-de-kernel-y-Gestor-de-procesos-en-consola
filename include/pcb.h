#ifndef PCB_H
#define PCB_H

#include <string>

namespace KernelSim {

enum class ProcessState {
    NEW,
    READY,
    RUNNING,
    PAUSED_BLOCKED,
    TERMINATED
};

struct PCB {
    int pid;
    std::string name;
    ProcessState state;
    int priority;

    // tiempos simulados
    int arrival_time;
    int burst_time;
    int remaining_burst; 

    // metricas de rendimiento
    int waiting_time;
    int turnaround_time;
    int response_time;
    bool has_started;

    PCB(int id, const std::string& n, int burst, int size = 8, int priority = 3, int arrival = 0);
};

// Conversión enum -> string para despliegue en CLI (retorna español)
std::string stateToString(ProcessState state);

} // namespace KernelSim

#endif