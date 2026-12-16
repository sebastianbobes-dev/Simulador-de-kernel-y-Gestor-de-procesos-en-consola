#include <iostream>
#include <cstdlib>
#include <pthread.h>
#include "hilo_CLI.h"
#include "scheduler.h"

// Eliminamos el prefijo std:: y usamos el espacio de nombres de nuestro simulador
using namespace std;
using namespace KernelSim;

int main() {
    cout << "==========================================================" << endl;
    cout << "  Simulador de Kernel y Gestor de Procesos (Fase II)     " << endl;
    cout << "  Sistemas Operativos - UCAB                              " << endl;
    cout << "==========================================================" << endl;
    cout << "[INFO]: Iniciando motor del kernel y concurrencia por hilos..." << endl << endl;

    pthread_t cli_thread;
    pthread_t scheduler_thread;

    // 1. Crear el Hilo CLI (Interfaz de Consola Interactiva)
    int result_cli = pthread_create(&cli_thread, NULL, runCLIThread, NULL);
    if (result_cli != 0) {
        cerr << "[ERROR CRÍTICO]: Falló la creación del Hilo CLI. Código de error: " 
             << result_cli << endl;
        return EXIT_FAILURE;
    }

    // 2. Crear el Hilo Motor (Planificador de CPU - Scheduler)
    int result_sched = pthread_create(&scheduler_thread, NULL, runSchedulerThread, NULL);
    if (result_sched != 0) {
        cerr << "[ERROR CRÍTICO]: Falló la creación del Hilo Motor de CPU. Código de error: " 
             << result_sched << endl;
        return EXIT_FAILURE;
    }

    cout << "[SISTEMA]: Ambos hilos (CLI y Scheduler) se están ejecutando en paralelo." << endl;
    cout << "[SISTEMA]: Escribe 'help' en la consola para ver la lista de comandos." << endl << endl;

    // 3. Esperar a que el Hilo CLI termine (por ejemplo, cuando el usuario ejecuta 'exit')
    pthread_join(cli_thread, NULL);

    // 4. Esperar la finalización limpia del Hilo Motor de CPU
    pthread_join(scheduler_thread, NULL);

    cout << endl << "==========================================================" << endl;
    cout << "[SISTEMA]: Simulación finalizada. Recursos liberados con éxito." << endl;
    cout << "==========================================================" << endl;

    return EXIT_SUCCESS;
}