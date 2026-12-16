#ifndef MMU_H
#define MMU_H

#include <map>
#include <string>
#include <vector>
#include <pthread.h>

//---------------------
// Estructuras de datos necesearias para la simulacion de memoria virtual
//---------------------

namespace KernelSim {

    //Constantes fijas de la memoria
    // use consextexpr para garantizar los valores constantes en timepo de compilacion
    constexpr int RAM_TOTAL_KB = 64;
    constexpr int FRAME_SIZE_KB = 8;
    constexpr int TOTAL_FRAMES = RAM_TOTAL_KB / FRAME_SIZE_KB;  //son  8 frames en total
    constexpr int RESIDENT_SET_LIMIT = 3;   

    enum ReplacementPolicy{
        POLICY_FIFO,
        POLICY_LRU
    }; 

    enum MemoryEventType{
        EVENT_PAGE_HIT,
        EVENT_PAGE_FAULT_ALLOC,
        EVENT_PAGE_FAULT_REPLACE
    };

    //representa un frame en memoria
    struct Frame{
        int frame_id;
        bool is_free;
        int owner_pid; // si esta en -1 el frame esta libre, de lo contrario el PID esta ocupado
        int loaded_page;
        int load_tick; //UTIL para el FIFO
        int last_access_tick; //utili para LRU

    };
    //entrada de la tabla de paginas de un proceso
    struct PageTableEntry{
        int page_number;
        int frame_number; //-1 si no esta cargada en memoria
        bool present;
        int load_tick; //tick en que se carga em memoria
        int last_access_tick; //tick en que se accede por ultima vez (HIT)
    };

    //estructura completa de memoria asociada a un proceso 
    struct ProcessMemoryInfo{
        int pid;
        std::string process_name;
        int size_kb;
        int total_pages;
        std::vector<int> ref_string; //secuencia alaetaroio de longitug burst_time
        std::vector<PageTableEntry> page_table; //tabla de paginas del proceso
        std::vector<int> resident_frames;    // ID de marcos fisicos asignados a este PID (tiene un maximo de 3 en teoria)
        
    };

    //registro cronologico de eveneto de memoriaa spara el comando 'pagefaults'
    struct MemoryEvent{
        int tick;
        int pid;
        std::string process_name;
        int requested_page;
        MemoryEventType type;
        int frame_assigned; //marco involucrado
        int victim_page; //pagina reemplazada en caso de reemplazo, -1 si no hubo reemplazo
        int victim_frame; //marco reemplazado en caso de reemplazo, -1 si no hubo reemplazo
    };

    //---------------------
    class MMU {
        private:
        std::vector<Frame> ram; 
        std::map<int, ProcessMemoryInfo> process_tables;
        std::vector<MemoryEvent> event_history;

        ReplacementPolicy policy;
        int total_hits;
        int total_faults;
        int total_replacements;

        mutable pthread_mutex_t mmu_mutex; //mutex para proteger el acceso a la MMU

        // helpers: sirven para divivir la logica de la MMU en funciones mas pequeñas y legibles
        int findFreeFrameLocked() const; //busca un frame libre en la RAM
        int selectVictimFrameLocked(ProcessMemoryInfo& proc_mem) const; //selecciona un frame a reemplazar segun la politica de reemplazo
        int selectGlobalVictimFrameLocked() const; //respaldo si la RAM global esta llena y el proceso no tiene marcos propios
        
        public:
        MMU();
        ~MMU();

        //control de concurrencia
        void lock();
        void unlock();

        void setReplacementPolicy(ReplacementPolicy new_policy);
        ReplacementPolicy getReplacementPolicy() const;
        std::string getPolicyName() const;

        // Ciclo de vida de memoria por proceso
        bool registerProcess(int pid, const std::string& name, int size_kb, int burst_time);
        void releaseProcessMemory(int pid); // Llamar al pasar el proceso a TERMINATED

        // Resolución de acceso en cada tick del motor (para completar lógica FIFO/LRU)
        bool accessPage(int pid, int page_number, int current_tick, MemoryEvent& out_event);

        // Consultas para comandos CLI ('mem', 'pagetable', 'pagefaults')
        std::vector<Frame> getRamSnapshot();
        bool getProcessMemorySnapshot(int pid, ProcessMemoryInfo& out_info);
        std::vector<MemoryEvent> getEventHistory();

        int getTotalHits() const;
        int getTotalFaults() const;
        int getTotalReplacements() const;
    };  

    extern MMU globalMMU;        

} // namespace KernelSim

#endif // MMU_H