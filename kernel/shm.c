#include "types.h"
#include "param.h"
#include "riscv.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "shm.h"

// El lock protege la pagina fisica y su contador, no los datos del usuario.
// Cada proceso tiene como maximo una referencia; SHMVA queda fuera de p->sz.
static struct {
  struct spinlock lock;
  char *page;
  int refs;
} shm;

void
shm_init(void)
{
  initlock(&shm.lock, "shm");
  shm.page = 0;
  shm.refs = 0;
}

// Solo el proceso actual (o su limpiador exclusivo) modifica su mapeo.
// No se toma p->lock: freeproc ya puede tenerlo adquirido.
uint64
shm_attach(struct proc *p, int id)
{
  pte_t *pte;

  if (id != 1 || p->pagetable == 0 || p->sz > SHMVA)
    return (uint64)-1;

  acquire(&shm.lock);
  if (p->shm_attached) {
    // Abrir de nuevo es idempotente: un solo cierre retira la referencia.
    release(&shm.lock);
    return SHMVA;
  }

  // Evitar el panic de mappages si existe un mapeo ajeno en SHMVA.
  pte = walk(p->pagetable, SHMVA, 0);
  if (pte && (*pte & PTE_V)) {
    release(&shm.lock);
    return (uint64)-1;
  }

  if (shm.page == 0) {
    if ((shm.page = kalloc()) == 0) {
      release(&shm.lock);
      return (uint64)-1;
    }
    // No exponer datos de un uso anterior de la pagina fisica.
    memset(shm.page, 0, PGSIZE);
  }

  // Compartir la misma PA, lectura/escritura de usuario, sin ejecucion.
  if (mappages(p->pagetable, SHMVA, PGSIZE, (uint64)shm.page,
               PTE_R | PTE_W | PTE_U) < 0) {
    // Un fallo no debe perder la pagina ni modificar referencias existentes.
    if (shm.refs == 0) {
      kfree(shm.page);
      shm.page = 0;
    }
    release(&shm.lock);
    return (uint64)-1;
  }

  shm.refs++;
  p->shm_attached = 1;
  sfence_vma();
#ifdef SHM_DEBUG
  // Evidencia opcional bajo el lock: PA y contador pertenecen al mismo estado.
  printk("shm attach pid=%d pa=%p refs=%d\n", p->pid, shm.page, shm.refs);
#endif
  release(&shm.lock);
  return SHMVA;
}

int
shm_detach(struct proc *p, int id)
{
  pte_t *pte;

  if (id != 1)
    return -1;

  acquire(&shm.lock);
  if (!p->shm_attached) {
    release(&shm.lock);
    return -1;
  }
  if (shm.refs < 1 || shm.page == 0 || p->pagetable == 0)
    panic("shm: invalid reference");
  // Detectar una referencia sin su PTE antes de liberar memoria aun mapeada.
  pte = walk(p->pagetable, SHMVA, 0);
  if (pte == 0 || (*pte & PTE_V) == 0 ||
      PTE2PA(*pte) != (uint64)shm.page)
    panic("shm: invalid mapping");

  // Retirar primero la PTE y la traduccion local. uvmunmap NO libera la PA:
  // otros procesos pueden seguir usandola; solo el gestor es su propietario.
  // xv6 no ejecuta un mismo proceso simultaneamente en varios harts, y el
  // trampoline invalida el TLB al cambiar de tabla: no hace falta shootdown.
  uvmunmap(p->pagetable, SHMVA, 1, 0);
  sfence_vma();
  p->shm_attached = 0;
  shm.refs--;
#ifdef SHM_DEBUG
  printk("shm detach pid=%d refs=%d\n", p->pid, shm.refs);
#endif
  if (shm.refs == 0) {
    kfree(shm.page);
#ifdef SHM_DEBUG
    // Se imprime despues de kfree: liberacion ejecutada, no solo prevista.
    printk("shm free pa=%p refs=0\n", shm.page);
#endif
    shm.page = 0;
  }
  release(&shm.lock);
  return 0;
}

// Limpieza idempotente para exit, exec exitoso y freeproc.
void
shm_detach_all(struct proc *p)
{
  (void)shm_detach(p, 1);
}
