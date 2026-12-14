#ifndef SCHEDULER_H
#define SCHEDULER_H
#include <string>

namespace KernelSim{

    enum class Algorithm{
        RR,     // Round Robin    
        SRTF    // Shortest Remaining Time First
    };

    void setAlgoritmo(Algorithm algoritmo, int quantum = 2);
    void setSpeed(int ms_tick);
    void startSimulacion();
    void pauseSimulacion();

    void* runSchedulerThread(void* arg);
}
#endif // SCHEDULER_H