#ifndef XV6_SHM_H
#define XV6_SHM_H

struct proc;

// Una pagina de 4096 bytes, identificada exclusivamente por id = 1.
// Requiere types.h antes de incluir este encabezado (uint64).
void shm_init(void);
uint64 shm_attach(struct proc *p, int id);
int shm_detach(struct proc *p, int id);
void shm_detach_all(struct proc *p);

#endif
