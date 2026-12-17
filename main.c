#define _GNU_SOURCE
#include <sys/resource.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <time.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>

#define REPO "/var/lib/gpkg/repo"
#define REPO_URL "https://github.com/oxodx/gpkg.git"
#define PORTS REPO "/packages"
#ifndef HELPER
#define HELPER "/usr/libexec/gpkg-build"
#endif
static char root[] = "/var/tmp/gpkg.XXXXXX";
#define DB "/var/lib/gpkg"

#define GREEN "\033[1;32m"
#define RED "\033[1;31m"
#define YELLOW "\033[1;33m"
#define RESET "\033[0m"

typedef struct {
  char name[64];
  char version[32];
  char source[8192];
  char depends[512], makedepends[512];
  int host;
} pkg;

static volatile sig_atomic_t buildPid = 0;
static volatile sig_atomic_t interrupted = 0;
#include <getopt.h>

static int dry = 0;
static int yes = 0;
static int force = 0;
static int cleanBuild = 0;
static int verbose = 0;
static int withMake = 0;
static int debugBuild = 0;
static int lockFd = -1;

static int lockDatabase(void) {
  if (mkdir(DB, 0755) != 0 && errno != EEXIST) return -1;
  lockFd = open(DB "/.lock", O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (lockFd < 0) {
    perror("database lock");
    return -1;
  }
  if (flock(lockFd, LOCK_EX | LOCK_NB) != 0) {
    fprintf(stderr, RED "       Error" RESET " another package transaction is running\n");
    close(lockFd);
    return -1;
  }
  return 0;
}

static void handleInterrupt(int sig) {
  (void)sig;
  int saved = errno;
  if (interrupted < 2) interrupted++;
  if (buildPid > 0) {
    kill(-buildPid, interrupted == 1 ? SIGINT : SIGKILL);
  }
  errno = saved;
}

static int run(char *dir, char *argv[], const char *logPath) {
  const char *activity = strcmp(argv[0], "git") == 0
    ? "Synchronizing..." : "Building...";
  int fd[2];

  if (pipe(fd) < 0) { return -1; }

  FILE *log = fopen(logPath ? logPath : "/dev/null", "a");

  if (!log) {
    close(fd[0]);
    close(fd[1]);
    return -1;
  }

  pid_t pid = fork();

  if (pid < 0) {
    fclose(log);
    close(fd[0]);
    close(fd[1]);
    return -1;
  }

  if (pid == 0) {
    setpgid(0, 0);
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);

    close(fd[0]);

    dup2(fd[1], STDOUT_FILENO);
    dup2(fd[1], STDERR_FILENO);

    close(fd[1]);
    fclose(log);

    if (dir && chdir(dir) < 0) {
      perror(dir);
      _exit(127);
    }

    execvp(argv[0], argv);
    perror(argv[0]);
    _exit(127);
  }

  close(fd[1]);

  setpgid(pid, pid);
  buildPid = pid;
  if (interrupted) {
    kill(-pid, interrupted == 1 ? SIGINT : SIGKILL);
  }

  FILE *output = fdopen(fd[0], "r");
  if (!output) {
    close(fd[0]);
    fclose(log);
    waitpid(pid, NULL, 0);
    return -1;
  }

  char lines[3][4096] = {0};
  char buffer[4096] = {0};
  size_t used = 0;
  int count = 0;
  int drawn = 0;
  int frame = 0;
  int interactive = !verbose && logPath && isatty(STDOUT_FILENO);
  time_t start = time(NULL);

  const char *spinner[] = {
    "⠋", "⠙", "⠹", "⠸", "⠼",
    "⠴", "⠦", "⠧", "⠇", "⠏"
  };

  struct pollfd pfd = {
    .fd = fd[0],
    .events = POLLIN
  };

  int flags = fcntl(fd[0], F_GETFL);
  if (flags >= 0)
    fcntl(fd[0], F_SETFL, flags | O_NONBLOCK);

  int done = 0;

  while (!done) {
    int ready = poll(&pfd, 1, 100);

    if (ready < 0 && errno != EINTR)
      break;

    if (ready > 0) {
      char chunk[4096];
      ssize_t n = read(fd[0], chunk, sizeof(chunk));

      if (n == 0) {
        done = 1;
      } else if (n > 0) {
        fwrite(chunk, 1, n, log);
        fflush(log);

        if (!interactive)
          fwrite(chunk, 1, n, stderr);

        for (ssize_t j = 0; j < n; j++) {
          unsigned char c = chunk[j];

          if (c == '\n') {
            buffer[used] = '\0';

            memcpy(lines[0], lines[1], sizeof(lines[0]));
            memcpy(lines[1], lines[2], sizeof(lines[1]));
            snprintf(lines[2], sizeof(lines[2]), "%s", buffer);

            if (count < 3) count++;
            used = 0;
          } else if (c != '\r' && used < sizeof(buffer) - 1) {
            buffer[used++] = (c < 32 || c == 127) ? ' ' : c;
          }
        }
      } else if (errno != EAGAIN && errno != EINTR) {
        done = 1;
      }
    }

    if (!interactive)
      continue;

    struct winsize ws = {0};
    int width = 80;

    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col)
      width = ws.ws_col;

    long elapsed = (long)difftime(time(NULL), start);

    char timer[32];
    snprintf(timer, sizeof(timer), "%02ld:%02ld:%02ld",
      elapsed / 3600,
      (elapsed / 60) % 60,
      elapsed % 60);

    printf("\033[?7l");

    if (drawn)
      printf("\r\033[%dA", drawn);

    for (int i = 3 - count; i < 3; i++) {
      printf("\r\033[2K\033[90m  %s %.*s" RESET "\r\n",
        i == 2 ? "└" : "│",
        width > 6 ? width - 6 : 0,
        lines[i]);
    }

    printf("\r\033[2K");

    if (!done) {
      printf(GREEN "  %s %s" RESET,
        spinner[frame++ % 10], activity);

      int column = width - (int)strlen(timer) + 1;

      if (column > 16)
        printf("\033[%dG\033[90m%s" RESET, column, timer);

      printf("\r\n");
    }

    printf("\033[?7h");
    fflush(stdout);

    drawn = count + (done ? 0 : 1);
  }
  fclose(output);
  fclose(log);

  int status;

  pid_t waited;
  do {
    waited = waitpid(pid, &status, 0);
  } while (waited < 0 && errno == EINTR);
  buildPid = 0;
  if (waited < 0 || interrupted) { return -1; }

  if (interactive && drawn && WIFEXITED(status) && WEXITSTATUS(status) == 0)
    printf("\r\033[%dA\033[J", drawn);
  if (logPath) printf(GREEN "         Log" RESET " %s\n", logPath);
  fflush(stdout);

  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static int validName(const char *name) {
  return name && *name && strlen(name) < 64 && name[0] != '.' &&
    strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_+.-") == strlen(name) &&
    strcmp(name, "repo") != 0;
}

static int syncRepo(void) {
  mkdir("/var/log/gpkg", 0755);
  const char *syncLog = "/var/log/gpkg/.sync.log";
  puts(GREEN "        Sync" RESET " Synchronizing package database...");
  fflush(stdout);
  char *dirs[] = {"mkdir", "-p", DB, NULL};
  if (run(NULL, dirs, NULL) != 0) return -1;
  if (access(REPO "/.git", F_OK) == 0) {
    char *pull[] = {"git", "-C", REPO, "pull", "--ff-only", NULL};
    return run(NULL, pull, syncLog);
  }
  char *clone[] = {"git", "clone", "--depth", "1", REPO_URL, REPO, NULL};
  return run(NULL, clone, syncLog);
}

static int ensureRepo(void) {
  if (access(PORTS, R_OK | X_OK) == 0)
    return 0;

  fprintf(stderr, RED "       Error" RESET
    " Package database unavailable. Run gpkg -S first.\n");

  return -1;
}

static int listPackages(int local, const char *query) {
  if (!local && ensureRepo() != 0) return -1;
  DIR *dir = opendir(local ? DB : PORTS);
  if (!dir) return -1;
  struct dirent *entry;
  while ((entry = readdir(dir))) {
    if (!validName(entry->d_name)) continue;
    if (query && !strcasestr(entry->d_name, query)) continue;
    char path[1024];
    struct stat st;
    snprintf(path, sizeof(path), "%s/%s%s", local ? DB : PORTS,
      entry->d_name, local ? "" : "/Pkgfile");
    if (lstat(path, &st) == 0 && S_ISREG(st.st_mode)) printf(isatty(STDOUT_FILENO) ? "  " GREEN "%s" RESET "\n" : "%s\n", entry->d_name);
  }
  closedir(dir);
  return 0;
}

static void readLine(FILE *file, char *buffer, int size) {
  buffer[0] = '\0';
  if (fgets(buffer, size, file) != NULL) {
    buffer[strcspn(buffer, "\n")] = '\0';
  }
}

// Read literal metadata without executing a Pkgfile on the host.
static int pkgLoad(char *name, pkg *package) {
  if (!validName(name)) return -1;
  char path[256], line[8192];
  snprintf(path, sizeof(path), PORTS "/%s/Pkgfile", name);
  FILE *fp = fopen(path, "r");
  if (!fp) return -1;
  memset(package, 0, sizeof(*package));
  int ok = 1;
  while (ok && fgets(line, sizeof(line), fp)) {
    char *key = line + strspn(line, " \t");
    if (!strncmp(key, "build", 5)) break;
    if (*key == '#' || *key == '\n') continue;
    char *val = strchr(key, '=');
    if (!val) { ok = 0; break; }
    *val++ = 0;
    val[strcspn(val, "\r\n")] = 0;
    if (!strcmp(key, "sha256")) {
      // The chroot validates checksum values.
      // Consume multiline checksum arrays here.
      if (*val == '(') {
        while (val[strcspn(val, "#)")] != ')') {
          if (!fgets(line, sizeof(line), fp)) {
            ok = 0;
            break;
          }
          val = line;
        }
      }
      continue;
    }
    if (!strcmp(key, "source")) {
      int multi = *val == '(';
      for (;;) {
        if (strlen(package->source) + strlen(val) + 2 > sizeof(package->source)) {
          ok = 0; break;
        }
        strcat(package->source, val);
        if (!multi || strchr(val, ')')) break;
        if (!fgets(line, sizeof(line), fp)) { ok = 0; break; }
        line[strcspn(line, "\r\n")] = 0;
        val = line;
      }
    } else if (!strcmp(key, "depends") || !strcmp(key, "makedepends")) {
      char *out = !strcmp(key, "depends") ? package->depends : package->makedepends;
      if (*val++ != '(') { ok = 0; break; }
      for (;;) {
        char *end = strchr(val, ')');
        if (end) *end = 0;
        char *comment = strchr(val, '#');
        if (comment) { *comment = 0; end = NULL; }
        char *token;
        while ((token = strsep(&val, " \t"))) {
          if (!*token) continue;
          size_t n = strlen(token);
          if (n >= 2 && (*token == '"' || *token == 39) && token[n-1] == *token) {
            token[n-1] = 0; token++;
          }
          if (!validName(token) || strlen(out)+strlen(token)+2 > sizeof(package->depends)) {
            ok = 0; break;
          }
          if (*out) strcat(out, " ");
          strcat(out, token);
        }
        if (!ok || end) break;
        if (!fgets(line, sizeof(line), fp)) { ok = 0; break; }
        line[strcspn(line, "\r\n")] = 0;
        val = line;
      }
    } else if (!strcmp(key, "name") || !strcmp(key, "version")) {
      val[strcspn(val, " \t")] = 0;
      size_t n = strlen(val);
      if (n >= 2 && (*val == '"' || *val == 39) && val[n-1] == *val) {
        val[n-1] = 0; val++;
      }
      if (!strcmp(key, "name") && !strcmp(val, name)) strcpy(package->name, val);
      else if (!strcmp(key, "version") && strlen(val) < sizeof(package->version))
        strcpy(package->version, val);
      else ok = 0;
    }
  }
  if (ferror(fp)) ok = 0;
  fclose(fp);
  return ok && *package->name && *package->version ? 0 : -1;
}

static int copyFile(char *from, char *to, mode_t mode) {
  int input = open(from, O_RDONLY);
  if (input < 0) { return -1; }
  unlink(to);
  int output = open(to, O_WRONLY | O_CREAT, mode);
  if (output < 0) {
    close(input);
    return -1;
  }

  char buffer[64 * 1024];
  ssize_t count;
  while ((count = read(input, buffer, sizeof(buffer))) > 0) {
    if (write(output, buffer, count) != count) {
      count = -1;
      break;
    }
  }
  fchmod(output, mode);
  close(input);
  close(output);
  return count < 0 ? -1 : 0;
}

static int copyLink(char *from, char *to) {
  char target[1024];
  ssize_t length = readlink(from, target, sizeof(target) - 1);
  if (length < 0) { return -1; }
  target[length] = '\0';
  unlink(to);
  return symlink(target, to);
}

static int installTree(char *staging, char *path, FILE *manifest) {
  char dirPath[1024];
  snprintf(dirPath, sizeof(dirPath), "%s%s", staging, path);
  DIR *dir = opendir(dirPath);
  if (dir == NULL) { return -1; }

  int result = 0;
  struct dirent *entry;
  while (result == 0 && (entry = readdir(dir)) != NULL) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
      continue;
    }

    char dest[1024];
    char from[2048];
    snprintf(dest, sizeof(dest), "%s/%s", path, entry->d_name);
    snprintf(from, sizeof(from), "%s%s", staging, dest);

    struct stat info;
    if (lstat(from, &info) < 0) {
      result = -1;
      break;
    }
    fprintf(manifest, "%s\n", dest);

    if (S_ISDIR(info.st_mode)) {
      mkdir(dest, info.st_mode);
      result = installTree(staging, dest, manifest);
    } else if (S_ISLNK(info.st_mode)) {
      result = copyLink(from, dest);
    } else {
      result = copyFile(from, dest, info.st_mode);
    }

    if (result < 0) { perror(dest); }
  }

  closedir(dir);
  return result;
}

static int saveVersion(pkg *p) {
  char path[512];
  if (mkdir(DB "/.versions", 0755) != 0 && errno != EEXIST) return -1;
  snprintf(path, sizeof(path), DB "/.versions/%.63s", p->name);
  FILE *file = fopen(path, "w");
  if (!file) return -1;
  int ok = fprintf(file, "%s\n", p->version) >= 0;
  return fclose(file) == 0 && ok ? 0 : -1;
}

static int getVersion(const char *name, char *version, size_t size) {
  char path[512];
  snprintf(path, sizeof(path), DB "/.versions/%s", name);
  FILE *file = fopen(path, "r");
  if (!file) return -1;
  readLine(file, version, size);
  fclose(file);
  return *version ? 0 : -1;
}

static int installFiles(pkg *package) {
  char pkgDir[256];
  char manifestPath[256];
  snprintf(pkgDir, sizeof(pkgDir), "%s/root/gpkg/%.63s/pkg", root, package->name);
  snprintf(manifestPath, sizeof(manifestPath), "%s/%.63s", DB, package->name);

  mkdir(DB, 0755);
  char temporary[512];
  snprintf(temporary, sizeof(temporary), "%s.tmp.XXXXXX", manifestPath);
  int fd = mkstemp(temporary);
  if (fd < 0) return -1;
  FILE *manifest = fdopen(fd, "w");
  if (!manifest) {
    close(fd);
    unlink(temporary);
    return -1;
  }
  if (manifest == NULL) {
    perror(manifestPath);
    return -1;
  }
  int result = installTree(pkgDir, "", manifest);
  if (fclose(manifest) != 0) result = -1;
  if (result == 0 && rename(temporary, manifestPath) != 0)
    result = -1;
  if (result != 0) unlink(temporary);
  if (result == 0) result = saveVersion(package);
  return result;
}

static int removePackage(char *name) {
  if (!validName(name)) return -1;
  char manifestPath[256];
  snprintf(manifestPath, sizeof(manifestPath), "%s/%s", DB, name);

  FILE *file = fopen(manifestPath, "r");
  if (file == NULL) {
    fprintf(stderr, RED "       Error" RESET " %s is not installed\n", name);
    return -1;
  }

  static char *paths[65536];
  int count = 0;
  char line[1024];
  while (count < 65536 && fgets(line, sizeof(line), file) != NULL) {
    line[strcspn(line, "\n")] = '\0';
    paths[count++] = strdup(line);
  }
  fclose(file);

  int failed = 0;
  for (int i = count - 1; i >= 0; i--) {
    struct stat st;
    if (lstat(paths[i], &st) == 0 && S_ISDIR(st.st_mode)) {
      free(paths[i]);
      continue;
    }
    if (remove(paths[i]) != 0 && errno != ENOENT) {
      if (errno != ENOTEMPTY) {
        perror(paths[i]);
        failed = 1;
      }
    }
    free(paths[i]);
  }
  if (failed) return -1;
  if (unlink(manifestPath) != 0) {
    perror(manifestPath);
    return -1;
  }
  char versionPath[512];
  snprintf(versionPath, sizeof(versionPath), DB "/.versions/%s", name);
  if (unlink(versionPath) != 0 && errno != ENOENT) perror(versionPath);
  printf(GREEN "     Removed" RESET " %s\n", name);
  return 0;
}

static int installed(char *name) {
  char manifestPath[512];
  snprintf(manifestPath, sizeof(manifestPath), "%s/%s", DB, name);
  return access(manifestPath, F_OK) == 0;
}

#define MAX_TRANSACTION 1024

static pkg transaction[MAX_TRANSACTION];
static char visiting[MAX_TRANSACTION][64];
static int transactionCount = 0;

static int visitingCount = 0;

static int resolve(char *name) {
  if (!validName(name)) return -1;

  for (int i = 0; i < transactionCount; i++)
    if (!strcmp(transaction[i].name, name)) return 0;
  for (int i = 0; i < visitingCount; i++) {
    if (!strcmp(visiting[i], name)) {
      fprintf(stderr, RED "       Error" RESET " circular dependency: %s\n", name);
      return -1;
    }
  }
  if (visitingCount >= MAX_TRANSACTION) return -1;
  static pkg pending[MAX_TRANSACTION];
  pkg *package = &pending[visitingCount];
  if (pkgLoad(name, package) != 0) {
    fprintf(stderr, RED "       Error" RESET " package not found: %s\n", name);
    return -1;
  }
  strcpy(visiting[visitingCount++], name);
  char dependencies[1024];
  snprintf(dependencies, sizeof(dependencies), "%s %s", package->depends, package->makedepends);
  char *rest = dependencies;
  char *dep;
  while ((dep = strtok_r(rest, " \t", &rest)) != NULL) {
    if (resolve(dep) != 0) {
      visitingCount--;
      return -1;
    }
  }
  visitingCount--;
  if (transactionCount >= MAX_TRANSACTION) return -1;
  transaction[transactionCount++] = *package;
  return 0;
}

static const char *dependencyStatus(const pkg *p) {
  if (!validName(p->name) || !validName(p->version))
    return "Unknown";

  char input[256], key[66], path[256];
  char id[65], output[65], modes[65];
  int in[2], out[2], status;

  int n = snprintf(
    input,
    sizeof input,
    "gpkg-version-v1 %s\n%s\n",
    p->name,
    p->version
  );

  if (n < 0 || (size_t)n >= sizeof input || pipe(in))
    return "Unknown";

  // The entire record fits in an empty Linux pipe.
  int ok = write(in[1], input, (size_t)n) == n;

  close(in[1]);

  if (!ok || pipe(out)) {
    close(in[0]);
    return "Unknown";
  }

  pid_t pid = fork();

  if (pid == 0) {
    close(out[0]);

    if (dup2(in[0], STDIN_FILENO) < 0 ||
        dup2(out[1], STDOUT_FILENO) < 0)
      _exit(127);

    if (in[0] > 1)
      close(in[0]);

    if (out[1] > 1)
      close(out[1]);

    execl(
      "/usr/bin/sha256sum",
      "sha256sum",
      (char *)NULL
    );

    _exit(127);
  }

  close(in[0]);
  close(out[1]);

  FILE *hash = fdopen(out[0], "r");

  if (hash) {
    ok = fscanf(hash, "%64[0-9a-f]", key) == 1 &&
         strlen(key) == 64;

    fclose(hash);
  } else {
    close(out[0]);
    ok = 0;
  }

  if (pid < 0)
    return "Unknown";

  pid_t done;

  do {
    done = waitpid(pid, &status, 0);
  } while (done < 0 && errno == EINTR);

  if (!ok || done != pid ||
      !WIFEXITED(status) || WEXITSTATUS(status))
    return "Unknown";

  snprintf(
    path,
    sizeof(path),
    DB "/store/.keys/%s",
    key
  );

  FILE *ref = fopen(path, "r");

  if (!ref)
    return errno == ENOENT ? "Build" : "Unknown";

  ok =
    fscanf(
      ref,
      "%64[0-9a-f] %64[0-9a-f] %64[0-9a-f]",
      id,
      output,
      modes
    ) == 3 &&
    strlen(id) == 64 &&
    strlen(output) == 64 &&
    strlen(modes) == 64;

  fclose(ref);

  if (!ok)
    return "Unknown";

  snprintf(
    path,
    sizeof(path),
    DB "/store/%s-%.63s",
    id,
    p->name
  );

  int fd = open(
    path,
    O_RDONLY | O_DIRECTORY | O_NOFOLLOW
  );

  if (fd < 0)
    return errno == ENOENT ? "Build" : "Unknown";

  struct stat st;

  ok =
    !fstatat(fd, "out", &st, AT_SYMLINK_NOFOLLOW) &&
    S_ISDIR(st.st_mode) &&
    !fstatat(fd, ".modes", &st, AT_SYMLINK_NOFOLLOW) &&
    S_ISREG(st.st_mode);

  close(fd);

  return ok ? "Stored" : "Unknown";
}

// Reverse topological order promotes shared dependencies even when first
// encountered through a build-only edge.
static int profile, buildOnly, realized;
static char outputs[MAX_TRANSACTION][130];

static int plan(char *name) {
  transactionCount = visitingCount = 0;
  if (resolve(name)) return -1;
  transaction[transactionCount-1].host = 1;
  for (int i = transactionCount-1; i >= 0; --i) {
    pkg *p = &transaction[i];
    if (withMake) p->host = 1;
    if (!p->host) continue;
    char deps[512], *rest = deps, *dep;
    strcpy(deps, p->depends);
    while ((dep = strsep(&rest, " "))) {
      for (int j = 0; j < i; ++j)
        if (!strcmp(transaction[j].name, dep)) transaction[j].host = 1;
    }
    if (!profile && i != transactionCount-1 && installed(p->name)) p->host = 0;
  }
  const char *status[MAX_TRANSACTION];
  int chrootCount = 0;

  for (int i = 0; i < transactionCount; ++i) {
    pkg *p = &transaction[i];

    if (!p->host)
      ++chrootCount;

    if (i < transactionCount - 1)
      status[i] = dependencyStatus(p);
  }

  int compact = !verbose && chrootCount > 3;

  if (compact) {
    struct winsize ws = {0};
    int width = 80;

    if (!ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) && ws.ws_col)
      width = ws.ws_col;

    puts("\n\033[1;36m Chroot only" RESET);

    const char *groups[] = {
      "Stored",
      "Build",
      "Unknown"
    };

    for (int g = 0; g < 3; ++g) {
      int col = 0;

      for (int i = 0; i < transactionCount - 1; ++i) {
        pkg *p = &transaction[i];

        if (p->host || strcmp(status[i], groups[g]))
          continue;

        char item[100];

        snprintf(
          item,
          sizeof item,
          "%.63s%s%.31s",
          p->name,
          g ? "-" : "",
          g ? p->version : ""
        );

        int len = (int)strlen(item);

        if (!col) {
          printf(
            "%s%12s" RESET " ",
            g ? YELLOW : "\033[90m",
            groups[g]
          );

          col = 13;
        } else if (col + 2 + len > width) {
          printf("\n%13s", "");
          col = 13;
        } else {
          printf("  ");
          col += 2;
        }

        fputs(item, stdout);
        col += len;
      }

      if (col)
        putchar('\n');
    }

    putchar('\n');
  }

  for (int i = 0; i < transactionCount; ++i) {
    pkg *p = &transaction[i];

    if (compact && !p->host) continue;

    int target = i == transactionCount - 1;
    int rebuild = target && cleanBuild;

    const char *action =
      rebuild ? "Rebuild" :
      target ? "Check" :
      status[i];

    printf(
      "%s%12s" RESET " %-24s %-12s %s%s" RESET "\n",
      p->host ? GREEN : "\033[1;36m",
      p->host ? (profile ? "Profile" : "Host") : "Chroot only",
      p->name,
      p->version,
      rebuild ? YELLOW : "\033[90m",
      action
    );
  }

  return 0;
}

static int executePlan(void) {
  if (interrupted) return -1;
  strcpy(root, "/var/tmp/gpkg.XXXXXX");
  if (!mkdtemp(root)) { perror("build directory"); return -1; }
  char *args[MAX_TRANSACTION+16] = {
    "env", "-i", "PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin",
    "LC_ALL=C.UTF-8", "unshare", "--mount", "--propagation", "private",
    "--pid", "--fork", "--kill-child", "--", HELPER, root, NULL
  };
  int n = 0;
  while (args[n]) n++;
  static char spec[MAX_TRANSACTION][1100];
  for (int i = 0; i < transactionCount; ++i) {
    pkg *p = &transaction[i];
    snprintf(spec[i], sizeof spec[i], "%.63s %d %.511s|%.511s", p->name,
             cleanBuild && (i == transactionCount - 1), p->depends, p->makedepends);
    args[n++] = spec[i];
  }
  args[n] = NULL;
  mkdir("/var/log/gpkg", 0755);
  unlink("/var/log/gpkg/build.log");
  int result = run(NULL, args, "/var/log/gpkg/build.log");
  if (result) fprintf(stderr, RED "       Error" RESET " Chroot build failed. See /var/log/gpkg/build.log\n");

  char *save[] = {
    HELPER, "--store", root,
    isatty(STDERR_FILENO) ? "tty" : "plain",
    "",
    debugBuild ? "keep" : "move",
    NULL
  };
  if (run(NULL, save, NULL) != 0) {
    fprintf(stderr, RED "       Error" RESET " Store failed or interrupted. Build retained at %s\n", root);
    return -1;
  }
  if (profile && !result) {
    const char *name = transaction[transactionCount-1].name;
    char path[512], id[65];

    snprintf(
      path, sizeof path,
      "%s/root/gpkg/%s/.profile-id",
      root, name
    );

    FILE *f = fopen(path, "r");

    if (!f ||
        fscanf(f, "%64[0-9a-f]", id) != 1 ||
        strlen(id) != 64 ||
        realized >= MAX_TRANSACTION) {
      fprintf(stderr, "Missing profile output for %s\n", name);
      result = -1;
    } else {
      snprintf(
        outputs[realized++],
        130,
        "%s-%.63s",
        id, name
      );
    }

    if (f)
      fclose(f);
  }

  for (int i = 0; !profile && !result && i < transactionCount; ++i) {
    if (interrupted) { result = -1; break; }
    if (transaction[i].host) result = installFiles(&transaction[i]);
  }
  if (result && debugBuild) {
    fprintf(stderr, YELLOW "       Debug" RESET
      " Failed build preserved at %s\n", root);
    fprintf(stderr, YELLOW "     Sources" RESET
      " %s/root/gpkg/\n", root);
    fprintf(stderr, YELLOW "         Log" RESET
      " /var/log/gpkg/build.log\n");
    return result;
  }
  pid_t child = fork();
  if (!child) {
    signal(SIGINT, SIG_IGN);
    signal(SIGTERM, SIG_IGN);
    execl("/bin/rm", "rm", "-rf", "--one-file-system", "--", root, (char *)NULL);
    _exit(127);
  }
  int status = -1;
  if (child > 0) while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
  if (status != 0) {
    fprintf(stderr, RED "       Error" RESET " Could not clean %s\n", root);
    return -1;
  }
  return result;
}

static int confirm(const char *action, char *name) {
  if (yes) return 1;

  char answer[32];

  printf(YELLOW "     Confirm" RESET
    " %s %s? [y/N] ", action, name);

  fflush(stdout);

  return fgets(answer, sizeof(answer), stdin) &&
    !interrupted &&
    (answer[0] == 'y' || answer[0] == 'Y');
}

static int recording;

static int install(char *name) {
  if (!profile && installed(name) && !force) {
    if (recording)
      return 0;

    printf(GREEN "   Installed" RESET
      " %s already installed. Use -f to retry or -cf for a clean rebuild.\n", name);
    return 0;
  }

  if (plan(name)) return -1;

  if (dry) return 0;

  if (!confirm(profile ? "Build profile output" : cleanBuild ? "Clean build" : force ? "Retry" : "Install", name)) {
    puts(YELLOW "   Cancelled" RESET
      " Transaction cancelled.");
    return recording ? -1 : 0;
  }

  if (executePlan()) return -1;

  puts(GREEN "        Done" RESET
    " Transaction completed successfully.");

  return 0;
}

static int infoPackage(char *name) {
  pkg package;
  char version[32];
  if (ensureRepo() != 0) return -1;
  if (pkgLoad(name, &package) != 0) {
    fprintf(stderr, RED "       Error" RESET " %s: no such package\n", name);
    return -1;
  }
  printf(GREEN "        Name" RESET " %s\n", package.name);
  printf(GREEN "     Version" RESET " %s\n", package.version);
  printf(GREEN "      Source" RESET " %s\n", package.source);
  printf(GREEN "     Depends" RESET " %s\n", *package.depends ? package.depends : "none");
  printf(GREEN " MakeDepends" RESET " %s\n", *package.makedepends ? package.makedepends : "none");
  printf(GREEN "   Installed" RESET " %s\n", installed(name) ? "yes" : "no");
  if (installed(name)) {
    printf(GREEN "       Local" RESET " %s\n", getVersion(name, version, sizeof(version)) == 0 ? version : "unknown");
  }
  return 0;
}

static int updateOne(char *name, int explicit) {
  pkg package;
  char old[32];
  if (!validName(name) || !installed(name)) return -1;
  char recipe[1024];
  snprintf(recipe, sizeof(recipe), PORTS "/%s/Pkgfile", name);
  if (access(recipe, R_OK) != 0) {
    fprintf(stderr, YELLOW "     Warning" RESET " %s is not in the repository\n", name);
    return explicit ? -1 : 0;
  }
  if (pkgLoad(name, &package) != 0) return -1;
  if (getVersion(name, old, sizeof(old)) != 0) {
    fprintf(stderr, YELLOW "     Warning" RESET " %s has no recorded version\n", name);
    if (explicit) return install(name);
    return 0;
  }
  if (strverscmp(old, package.version) == 0) {
    if (explicit) return install(name);
    return 0;
  }
  if (strverscmp(old, package.version) > 0) return 0;
  printf(GREEN "      Update" RESET " %s %s -> %s\n", name, old, package.version);
  if (plan(name)) return -1;
  if (dry) return 0;
  if (yes) return executePlan();

  printf(YELLOW "     Confirm" RESET " Upgrade %s from %s to %s? [Y/n] ",
    name, old, package.version);
  fflush(stdout);
  char answer[32];
  if (interrupted || !fgets(answer, sizeof(answer), stdin) || interrupted) return -1;
  if (answer[0] != 10 && answer[0] != 121 && answer[0] != 89)
    return 0;
  return executePlan();
}

static int updatePackages(char *name) {
  if (access(PORTS, R_OK | X_OK) != 0) {
    fprintf(stderr, RED "       Error" RESET
      " Package database unavailable. Run gpkg -S first.\n");
    return -1;
  }
  if (name) return updateOne(name, 1);
  puts(GREEN "       Check" RESET " Checking installed packages...");
  DIR *dir = opendir(DB);
  if (!dir) return -1;
  struct dirent *entry;
  int result = 0;
  while ((entry = readdir(dir)) != NULL) {
    if (!validName(entry->d_name)) continue;
    char path[512];
    struct stat info;
    snprintf(path, sizeof(path), DB "/%s", entry->d_name);
    if (lstat(path, &info) == 0 && S_ISREG(info.st_mode)) {
      if (updateOne(entry->d_name, 0) != 0) result = -1;
    }
  }
  closedir(dir);
  if (result == 0) puts(GREEN "        Done" RESET " Update check completed.");
  return result;
}


static void usage(void) {
  puts(GREEN "gpkg" RESET " [options] [package ...]\n");

  puts("\033[1mOperations\033[0m");

  puts(GREEN "      (default)         " RESET
    " Install a package");

  puts(GREEN "  -g, --gc              " RESET
    " Collect obsolete store entries (-n previews)");

  puts(GREEN "  -S, --sync            " RESET
    " Synchronize package database");

  puts(GREEN "  -u, --update          " RESET
    " Upgrade packages using local database");

  puts(GREEN "  -r, --remove          " RESET
    " Remove a package");

  puts(GREEN "  -s, --search          " RESET
    " Search recipes or list all");

  puts(GREEN "  -l, --installed       " RESET
    " List installed packages");

  puts(GREEN "  -Q, --info            " RESET
    " Show package details");

  puts("\n\033[1mOptions\033[0m");

  puts(YELLOW "  -n, --dry-run         " RESET
    " Preview using local recipes");

  puts(YELLOW "  -y, --yes             " RESET
    " Skip confirmation prompts");

  puts(YELLOW "  -c, --clean           " RESET
    " Skip the target cache only (add -f if installed)");

  puts(YELLOW "  -f, --force           " RESET
    " Force a retry using valid cached outputs");

  puts(YELLOW "  -m, --with-makedepends" RESET
    " Install build tools on the host");

  puts(YELLOW "  -d, --debug           " RESET
    " Keep failed build directories");

  puts(YELLOW "  -v, --verbose         " RESET
    " Show full dependency rows and stream build output");

  puts("      --closure ID      List recorded runtime closure");
  puts("      --system          Build and activate a system profile");
  puts("      --build           Build a profile without activation");
  puts("      --switch [FILE]   Apply and record Lua configuration");
  puts("      --generations     List configuration generations");
  puts("      --rollback ID     Reapply a saved package list");
  puts("      --rebuild [FILE]  Apply Lua package configuration");
  puts("      --pin ID          Keep a store entry and its closure");
  puts("      --unpin ID        Remove a manual GC root");
  puts(YELLOW "  -h, --help            " RESET
    " Show this help menu");

  puts("\n\033[1mExamples\033[0m");

  puts("  gpkg firefox");
  puts("  gpkg -S");
  puts("  gpkg -Su");
  puts("  gpkg -Suy");
  puts("  gpkg -S firefox");
  puts("  gpkg -u firefox");
  puts("  gpkg -fy ninja");
  puts("  gpkg -s python");
  puts("  gpkg -dv meson");
  puts("  gpkg -n firefox");
}


static char session[33][65];
static int sessionCount;

static int readConfig(const char *path, char **args) {
  static char names[MAX_TRANSACTION][65];

  int fd[2], status, n = 0;

  if (pipe(fd)) {
    perror("pipe");
    return -1;
  }

  pid_t pid = fork();

  if (pid == 0) {
    close(fd[0]);

    if (dup2(fd[1], STDOUT_FILENO) < 0)
      _exit(1);

    if (fd[1] != STDOUT_FILENO)
      close(fd[1]);

    struct rlimit mem = {
      128UL << 20,
      128UL << 20
    };

    if (setrlimit(RLIMIT_AS, &mem))
      _exit(1);

    alarm(5);

    execl(
      HELPER "-lua",
      "gpkg-lua",
      "-E",
      HELPER "-config.lua",
      path,
      (char *)NULL
    );

    perror(HELPER "-lua (run make install)");
    _exit(1);
  }

  close(fd[1]);

  if (pid < 0) {
    perror("fork");
    close(fd[0]);
    return -1;
  }

  FILE *in = fdopen(fd[0], "r");
  int bad = !in;

  if (in) {
    char line[65];

    while (fgets(line, sizeof line, in)) {
      char *end = strchr(line, '\n');

      if (!end || n == MAX_TRANSACTION) {
        bad = 1;
        break;
      }

      *end = 0;

      if (*line == '@' || *line == ':') {
        if (sessionCount >= 33 || !validName(line + 1)) {
          bad = 1;
          break;
        }

        strcpy(session[sessionCount++], line);
        continue;
      }

      if (!validName(line) || *line == '-') {
        bad = 1;
        break;
      }

      args[n] = strcpy(names[n], line);
      ++n;
    }

    bad |= ferror(in);
    fclose(in);
  } else {
    close(fd[0]);
  }

  pid_t result;

  do {
    result = waitpid(pid, &status, 0);
  } while (result < 0 && errno == EINTR);

  if (bad || result != pid ||
      !WIFEXITED(status) || WEXITSTATUS(status)) {
    fprintf(stderr, RED "       Error" RESET
      " Lua configuration failed.\n");
    return -1;
  }

  return n;
}

int main(int argc, char **argv) {
  int rebuild = 0, history = 0;
  char *rollback = NULL;
  char snapshot[256];
  static const struct option options[] = {
    {"system", no_argument, NULL, 306},
    {"build", no_argument, NULL, 307},
    {"generations", no_argument, NULL, 304},
    {"rollback", required_argument, NULL, 305},
    {"switch", no_argument, NULL, 303},
    {"rebuild", no_argument, NULL, 303},
    {"closure", no_argument, NULL, 300},
    {"pin", no_argument, NULL, 301},
    {"unpin", no_argument, NULL, 302},
    {"gc",               no_argument, NULL, 'g'},
    {"sync",             no_argument, NULL, 'S'},
    {"update",           no_argument, NULL, 'u'},
    {"remove",           no_argument, NULL, 'r'},
    {"search",           no_argument, NULL, 's'},
    {"installed",        no_argument, NULL, 'l'},
    {"info",             no_argument, NULL, 'Q'},
    {"dry-run",          no_argument, NULL, 'n'},
    {"yes",              no_argument, NULL, 'y'},
    {"clean",            no_argument, NULL, 'c'},
    {"force",            no_argument, NULL, 'f'},
    {"with-makedepends", no_argument, NULL, 'm'},
    {"debug",            no_argument, NULL, 'd'},
    {"verbose",          no_argument, NULL, 'v'},
    {"help",             no_argument, NULL, 'h'},
    {NULL, 0, NULL, 0}
  };

  int refresh = 0;
  int operation = 0;
  int option;
  int tools = 0;

  if (argc == 1) {
    usage();
    return 0;
  }

  while ((option = getopt_long(
      argc, argv, "gSurslQnyfcmdvh",
      options, NULL)) != -1) {

    switch (option) {
      case 306:
        profile = 1;
        break;

      case 307:
        buildOnly = 1;
        break;

      case 304:
        history = 1;
        break;

      case 305:
        rollback = optarg;
        break;

      case 303:
        rebuild = 1;
        break;

      case 'S':
        refresh = 1;
        break;

      case 'h':
        usage();
        return 0;

      case 'n':
        dry = 1;
        break;

      case 'y':
        yes = 1;
        break;

      case 'c':
        cleanBuild = 1;
        break;
      case 'f':
        force = 1;
        break;

      case 'm':
        tools = 1;
        break;

      case 'd':
        debugBuild = 1;
        break;

      case 'v':
        verbose = 1;
        break;

      case '?':
        return 2;

      default:
        if (operation && operation != option)
          goto invalid;

        operation = option;
        break;
    }
  }

  if (buildOnly && !profile)
    goto invalid;

  if (profile && (history || rollback)) {
    if (operation || tools || refresh ||
        force || cleanBuild || rebuild ||
        buildOnly || optind != argc ||
        (history && rollback))
      goto invalid;

    if (rollback && !dry &&
        (geteuid() || lockDatabase() ||
         fcntl(lockFd, F_SETFD, 0) < 0))
      return 1;

    execl(
      "/usr/bin/python3",
      "python3",
      "-I",
      HELPER "-system",
      DB,
      history ? "list" : dry ? "preview" : "activate",
      rollback,
      (char *)NULL
    );

    perror("system profile");
    return 1;
  }

  if (profile)
    rebuild = 1;

  if (history) {
    if (rebuild || rollback || operation || tools ||
        refresh || dry || force || cleanBuild || yes ||
        verbose || debugBuild || optind != argc)
      goto invalid;

    execl(
      "/usr/bin/python3",
      "python3",
      "-I",
      HELPER "-profiles",
      DB,
      "list",
      (char *)NULL
    );

    perror("profiles");
    return 1;
  }

  if (rollback) {
    if (rebuild || optind != argc || !*rollback ||
        strlen(rollback) > 12 ||
        strspn(rollback, "0123456789") != strlen(rollback))
      goto invalid;

    snprintf(
      snapshot,
      sizeof snapshot,
      DB "/.generations/%s.lua",
      rollback
    );

    rebuild = 1;
  }

  if (rebuild) {
    recording = 1;
    if (operation || tools || argc - optind > 1)
      goto invalid;

    static char *args[MAX_TRANSACTION + 1];

    const char *file = argv[optind]
      ? argv[optind]
      : "/etc/gpkg/config.lua";

    argc = readConfig(rollback ? snapshot : file, args);

    if (argc < 0)
      return 1;

    if (dry && sessionCount)
      printf(GREEN "     Session" RESET
        " X11  %s\n", session[0] + 1);

    if (!argc) {
      if (dry) {
        puts("No packages declared.");
        return 0;
      }

      if (geteuid() || lockDatabase())
        return 1;

      goto record;
    }

    argv = args;
    optind = 0;
  }

  char *name = argv[optind];

  if (operation >= 300) {
    if (argc - optind != 1 || refresh || force || cleanBuild || tools ||
        verbose || debugBuild || dry || yes || geteuid()) goto invalid;

    if (lockDatabase() || fcntl(lockFd, F_SETFD, 0) < 0)
      return 1;

    const char *actions[] = {"closure", "pin", "unpin"};

    execl("/usr/bin/python3", "python3", "-I", HELPER "-gc",
          actions[operation - 300], name, (char *)NULL);

    perror("gpkg store");
    return 1;
  }

  if (operation == 'g') {
    if (name || refresh || force || cleanBuild || tools ||
        verbose || debugBuild)
      goto invalid;

    if (!dry) {
      if (geteuid()) {
        fprintf(stderr, RED "       Error" RESET
          " Root privileges required.\n");
        return 1;
      }

      if (lockDatabase())
        return 1;

      if (fcntl(lockFd, F_SETFD, 0) < 0) {
        perror("lock");
        return 1;
      }
    }

    execl(
      "/usr/bin/python3",
      "python3",
      "-I",
      HELPER "-gc",
      dry ? "preview" : yes ? "yes" : "ask",
      (char *)NULL
    );

    perror("gpkg gc");
    return 1;
  }

  if (refresh && operation && operation != 'u') {
    fprintf(stderr, RED "       Error" RESET
      " Cannot combine --sync with this operation.\n");
    return 2;
  }


  if (argc - optind > 1 && operation && operation != 'u')
    goto invalid;

  if (!name && ((!operation && !refresh) ||
      operation == 'Q' || operation == 'r'))
    goto invalid;

  if (name && operation == 'l')
    goto invalid;

  for (int i = optind; i < argc; ++i)
    if (operation != 's' && !validName(argv[i]))
      goto invalid;

  // A standalone sync has no installation target to force.
  if (refresh && !operation && !name) force = 0;

  if ((tools || force || cleanBuild) &&
      (!name || (operation && operation != 'u')))
    goto invalid;

  if (operation == 'r' && (debugBuild || verbose))
    goto invalid;

  /*
   * Read-only operations
   */
  if (operation == 's' ||
      operation == 'l' ||
      operation == 'Q') {

    if (yes || dry || debugBuild || verbose)
      goto invalid;

    if (operation == 'Q')
      return infoPackage(name) != 0;

    return listPackages(operation == 'l', name) != 0;
  }

  /*
   * Signal handling
   */
  struct sigaction sa = {0};

  sa.sa_handler = handleInterrupt;
  sigemptyset(&sa.sa_mask);

  sigaction(SIGINT, &sa, NULL);
  sigaction(SIGTERM, &sa, NULL);

  /*
   * Dry-run operations do not acquire a database
   * lock, refresh repositories or execute builds.
   */
  if (dry) {
    if (refresh && !operation && !name) {
      puts(YELLOW "     Dry run" RESET
        " Would synchronize package database.");
      return 0;
    }

    puts(YELLOW "     Dry run" RESET
      " No changes or repository refresh.");

    if (operation != 'r' &&
        access(PORTS, R_OK | X_OK) != 0) {
      perror(PORTS);
      return 1;
    }
  } else {
    if (geteuid() != 0) {
      fprintf(stderr, RED "       Error" RESET
        " Root privileges required.\n");
      return 1;
    }

    if (lockDatabase() != 0)
      return 1;
  }

  /*
   * Package removal
   */
  if (operation == 'r') {
    if (!installed(name)) {
      fprintf(stderr, RED "       Error" RESET
        " %s is not installed.\n", name);
      return 1;
    }

    printf(YELLOW "      Remove" RESET
      " %s\n", name);

    if (dry) return 0;

    if (!confirm("Remove", name)) {
      puts(YELLOW "   Cancelled" RESET
        " Transaction cancelled.");
      return 0;
    }

    return removePackage(name) != 0;
  }

  /*
   * Full system update
   */
  if (refresh) {
    if (!dry && (syncRepo() != 0 || interrupted))
      return 1;

    if (!name && !operation) {
      puts(GREEN "        Done" RESET
        " Package database synchronized.");
      return 0;
    }
  }

  if (operation == 'u') {
    int requestedForce = force, requestedClean = cleanBuild;
    cleanBuild = 0;
    force = 0;
    int rc = updatePackages(NULL);
    force = requestedForce;
    cleanBuild = requestedClean;
    if (rc != 0 || interrupted)
      return 1;

    if (!name)
      return 0;
  } else {
    if (!dry && ensureRepo() != 0)
      return 1;
  }

  /*
   * Default installation operation
   */
  withMake = tools;

  int count = 0;
  char **targets = argv + optind;

  // Preserve argument order and remove duplicate targets.
  for (int i = optind; i < argc; ++i) {
    int j = 0;

    while (j < count && strcmp(targets[j], argv[i]))
      ++j;

    if (j == count)
      targets[count++] = argv[i];
  }

  // Validate dependency trees before installation.
  if (count > 1) {
    for (int i = 0; i < count; ++i) {
      if (!profile && !force && installed(targets[i]))
        continue;

      transactionCount = visitingCount = 0;

      if (interrupted || resolve(targets[i]))
        return 1;
    }
  }

  // Process each explicitly requested package.
  for (int i = 0; i < count; ++i) {
    if (interrupted || install(targets[i]) != 0)
      return 1;
  }

  if (!rebuild || dry || interrupted)
    return interrupted != 0;

  argc = count;
  argv = targets;

record:
  if (profile && realized != argc) return 1;
  for (int i = 0; i < argc; ++i) {
    if (!profile && !installed(argv[i])) {
      fprintf(stderr, RED "       Error" RESET
        " Generation incomplete. Missing %s\n", argv[i]);
      return 1;
    }
  }

  if (interrupted || fcntl(lockFd, F_SETFD, 0) < 0)
    return 1;

  char *cmd[MAX_TRANSACTION + 39] = {
    "python3",
    "-I",
    profile ? HELPER "-system" : HELPER "-profiles",
    DB,
    profile ? (buildOnly ? "build" : "switch") : "save"
  };

  for (int i = 0; i < argc; ++i)
    cmd[i + 5] = profile ? outputs[i] : argv[i];

  for (int i = 0; i < sessionCount; ++i)
    cmd[argc + 5 + i] = session[i];

  fflush(stdout);

  execv("/usr/bin/python3", cmd);
  perror("profiles");
  return 1;

invalid:
  fprintf(stderr, RED "       Error" RESET
    " Invalid arguments. See gpkg -h.\n");

  return 2;
}
