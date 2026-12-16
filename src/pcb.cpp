#include "pcb.h"
using namespace std;
namespace KernelSim {
    //constructor
PCB::PCB(int id, const std::string& n, int burst, int size, int priority, int arrival)
    : 
      pid(id),
      name(n),
      state(ProcessState::NEW),
      priority(priority),
      arrival_time(arrival),
      burst_time(burst),
      remaining_burst(burst),
      waiting_time(0),
      turnaround_time(0),
      response_time(-1),   // -1 = aún no ha arrancado
      has_started(false) {
    // size se conserva solo por compatibilidad de firma; la MMU es dueña de la memoria
    (void)size;
}

    //conversor a string
    string stateToString(ProcessState state) {
        switch (state) {
            case ProcessState::NEW:
                return "NUEVO";
            case ProcessState::READY:
                return "LISTO";
            case ProcessState::RUNNING:
                return "EJECUCION";
            case ProcessState::PAUSED_BLOCKED:
                return "PAUSADO_BLOQUEADO";
            case ProcessState::TERMINATED:
                return "FINALIZADO";
            default:
                return "DESCONOCIDO";
        }
    }
}