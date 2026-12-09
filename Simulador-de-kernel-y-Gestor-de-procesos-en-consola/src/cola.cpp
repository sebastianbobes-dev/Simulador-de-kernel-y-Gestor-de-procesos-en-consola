#include "cola.h"

using namespace std;

namespace KernelSim{
    ProcesoCola globalCola; // Instancia global de la clase ProcesoCola
    int nextPID = 1; 

    //constructor: inicializa el cerrojo mutex
    ProcesoCola::ProcesoCola() {
        pthread_mutex_init(&lock, nullptr);
    }
    //destructor: libera el espacio de memoria de los PCB y destruye el cerrojo mutex
    ProcesoCola::~ProcesoCola() {
        pthread_mutex_destroy(&lock);
        for (PCB* proceso : procesos) {
            delete proceso; // Liberar memoria de cada PCB
        }
        procesos.clear();       
    }

    //anade un proceo protegiiendo la seccion critica
    void ProcesoCola::addProceso(PCB* proceso) {
        lockCola();
        procesos.push_back(proceso);
        unlockCola();
    }

    //buscqueda de un proceso por su PID
    PCB* ProcesoCola::getProcesoByPID(int pid) {
        lockCola();
        PCB* encontrado = nullptr;
        for (PCB* proceso : procesos) {
            if (proceso->pid == pid) {
                encontrado = proceso;
                break;
            }
        }
        unlockCola();
        return encontrado; // Retorna nullptr si no se encuentra el proceso
    }

    //retorna una copia de los punteros para el comando ps
    vector<PCB*> ProcesoCola::getAllProcesos() {
        lockCola();
        vector<PCB*> copiaCola = procesos; // Copia de la cola para evitar problemas de concurrencia
        unlockCola();
        return copiaCola;
    }

    //mutex manuales para iteraciones extensas
    void ProcesoCola::lockCola() {
        pthread_mutex_lock(&lock);
    }
    void ProcesoCola::unlockCola() {
        pthread_mutex_unlock(&lock);
    }
    
}
