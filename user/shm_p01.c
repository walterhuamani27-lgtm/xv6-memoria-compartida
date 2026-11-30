#include "kernel/types.h"
#include "user/user.h"
#include "user/shm_test.h"

#define PAGE_BYTES 4096

static uchar
pattern(int i)
{
  return (i * 37 + 19) % 251;
}

int
main(void)
{
  int to_child[2], to_parent[2];
  check(pipe(to_child) == 0 && pipe(to_parent) == 0, "crear pipes");
  uchar *page = (uchar *)open_shared();
  memset(page, 0, PAGE_BYTES);
  int parent = getpid();
  int child = fork();
  check(child >= 0, "fork");
  if (child == 0) {
    close(to_child[1]);
    close(to_parent[0]);
    // Ademas verifica que fork NO hereda la referencia del padre.
    check(shm_close(1) == -1, "fork no debe heredar SHM");
    page = (uchar *)open_shared();
    signal_peer(to_parent[1], 'R');
    await_peer(to_child[0], 'D');
    // El padre escribio DESPUES de fork y de nuestra apertura explicita.
    for (int i = 0; i < PAGE_BYTES; i++)
      check(page[i] == pattern(i), "patron padre -> hijo");
    printf("P01 hijo pid=%d: leyo 4096 bytes escritos por padre pid=%d\n",
           getpid(), parent);
    for (int i = 0; i < PAGE_BYTES; i++)
      page[i] ^= 0xff;
    check(shm_close(1) == 0, "cierre hijo");
    signal_peer(to_parent[1], 'A');
    close(to_child[0]);
    close(to_parent[1]);
    exit(0);
  }

  close(to_child[0]);
  close(to_parent[1]);
  await_peer(to_parent[0], 'R');
  for (int i = 0; i < PAGE_BYTES; i++)
    page[i] = pattern(i);
  signal_peer(to_child[1], 'D');
  await_peer(to_parent[0], 'A');
  for (int i = 0; i < PAGE_BYTES; i++)
    check(page[i] == (uchar)(pattern(i) ^ 0xff), "patron hijo -> padre");
  wait_child(child);
  check(shm_close(1) == 0, "cierre padre");
  close(to_child[1]);
  close(to_parent[0]);
  printf("P01 padre pid=%d: verifico 4096 bytes modificados por hijo pid=%d\n",
         parent, child);
  printf("P01 PASS: misma pagina compartida; visibilidad bidireccional\n");
  exit(0);
}
