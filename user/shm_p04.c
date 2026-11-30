#include "kernel/types.h"
#include "user/user.h"
#include "user/shm_test.h"

#define ROUNDS 1000
#define WORDS  1000

// 4008 bytes: cabe en una pagina e incluye secuencia y respuesta.
struct exchange {
  uint sequence;
  uint reply;
  uint data[WORDS];
};
typedef char exchange_fits_page[(sizeof(struct exchange) <= 4096) ? 1 : -1];

static uint
value(uint round, uint index)
{
  return round * 1009U + index * 37U;
}

int
main(void)
{
  int to_child[2], to_parent[2];
  check(pipe(to_child) == 0 && pipe(to_parent) == 0, "crear pipes");
  struct exchange *m = (struct exchange *)open_shared();
  int child = fork();
  check(child >= 0, "fork");
  if (child == 0) {
    close(to_child[1]);
    close(to_parent[0]);
    m = (struct exchange *)open_shared();
    signal_peer(to_parent[1], 'R');
    for (uint round = 1; round <= ROUNDS; round++) {
      // Estado D: el padre publico una solicitud y cede el acceso al hijo.
      await_peer(to_child[0], 'D');
      check(m->sequence == round && m->reply == 0, "secuencia solicitud");
      for (uint i = 0; i < WORDS; i++) {
        check(m->data[i] == value(round, i), "datos recibidos por hijo");
        m->data[i] ^= 0xa5a5a5a5U;
      }
      m->reply = round;
      // Estado A: respuesta publicada; hasta el siguiente D no se toca SHM.
      signal_peer(to_parent[1], 'A');
    }
    check(shm_close(1) == 0, "cierre hijo");
    close(to_child[0]);
    close(to_parent[1]);
    exit(0);
  }

  close(to_child[0]);
  close(to_parent[1]);
  await_peer(to_parent[0], 'R');
  for (uint round = 1; round <= ROUNDS; round++) {
    m->sequence = round;
    m->reply = 0;
    for (uint i = 0; i < WORDS; i++)
      m->data[i] = value(round, i);
    signal_peer(to_child[1], 'D');
    // No escribir de nuevo hasta recibir A y verificar toda la respuesta.
    await_peer(to_parent[0], 'A');
    check(m->sequence == round && m->reply == round, "secuencia respuesta");
    for (uint i = 0; i < WORDS; i++)
      check(m->data[i] == (value(round, i) ^ 0xa5a5a5a5U),
            "datos recibidos por padre");
  }
  wait_child(child);
  check(shm_close(1) == 0, "cierre padre");
  close(to_child[1]);
  close(to_parent[0]);
  printf("P04 PASS: %d rondas; %d palabras por ronda en ambos sentidos\n",
         ROUNDS, WORDS);
  printf(
    "P04 protocolo R/D/A: datos en SHM; pipes solo tokens; barreras de memoria\n");
  exit(0);
}
