#ifndef COLA_H
#define COLA_H

#include "pcb.h"
#include <vector>
#include <pthread.h>

namespace KernelSim {
    class ProcesoCola {
        private:
        std::vector<PCB*> procesos;
        pthread_mutex_t lock;

        public:
        ProcesoCola();
        ~ProcesoCola();

        void addProceso(PCB* proceso);
        PCB* getProcesoByPID(int pid);
        std::vector<PCB*> getAllProcesos();
        PCB* getProcesoByPIDLocked(int pid) const;
        std::vector<PCB*> getAllProcesosLocked() const;

        void lockCola();
        void unlockCola();
    };   

}

#endif