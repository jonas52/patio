// Lance le serveur de la télécommande seul, piloté par les tests via l'entrée standard.
// Arguments : page HTML, pochette, icône. Ordres : "state JSON", "token CODE", "restart".
#include "../src/remote.h"

static void onCommand(void* ctx, const char* what, double value, int index) {
  printf("CMD %s %g %d\n", what, value, index);
  fflush(stdout);
}

static char* readFile(const char* path, size_t* size) {
  FILE* f = fopen(path, "rb");
  if (!f) {
    perror(path);
    exit(1);
  }
  fseek(f, 0, SEEK_END);
  *size = (size_t)ftell(f);
  rewind(f);
  char* data = malloc(*size + 1);
  *size = fread(data, 1, *size, f);
  data[*size] = 0;
  fclose(f);
  return data;
}

int main(int argc, char** argv) {
  if (argc < 4)
    return 2;
  size_t size;
  Remote* remote = remoteNew(readFile(argv[1], &size), onCommand, NULL);
  char* art = readFile(argv[2], &size);
  remoteSetArt(remote, art, size);
  remote->icon = readFile(argv[3], &size);
  remote->iconLen = size;

  bool withoutToken = remoteStart(remote, "127.0.0.1");
  remoteSetToken(remote, "0123456789abcdef0123456789abcdef");
  bool publicAddress = remoteStart(remote, "8.8.8.8");
  if (withoutToken || publicAddress || !remoteStart(remote, "127.0.0.1"))
    return 1;
  printf("PORT %d\n", remote->port);
  fflush(stdout);

  static char line[65536];
  while (fgets(line, sizeof line, stdin)) {
    line[strcspn(line, "\n")] = 0;
    if (!strncmp(line, "state ", 6))
      remoteSetState(remote, line + 6);
    if (!strncmp(line, "token ", 6))
      remoteSetToken(remote, line + 6);
    if (!strcmp(line, "restart")) {
      remoteStop(remote);
      if (!remoteStart(remote, "127.0.0.1"))
        return 1;
    }
    puts("OK");
    fflush(stdout);
  }
  remoteStop(remote);
  return 0;
}
