#define _GNU_SOURCE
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
#define WORK "/var/cache/gpkg/build"
#define DB "/var/lib/gpkg"

typedef struct {
  char name[64];
  char version[32];
  char source[8192];
  char depends[512];
} pkg;

static volatile sig_atomic_t buildPid = 0;
static volatile sig_atomic_t interrupted = 0;
static int cleanBuild = 0;
static int lockFd = -1;

static int lockDatabase(void) {
  if (mkdir(DB, 0755) != 0 && errno != EEXIST) return -1;
  lockFd = open(DB "/.lock", O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (lockFd < 0) {
    perror("database lock");
    return -1;
  }
  if (flock(lockFd, LOCK_EX | LOCK_NB) != 0) {
    fprintf(stderr, "\033[1;31m       Error\033[0m another package transaction is running\n");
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
  int interactive = logPath && isatty(STDOUT_FILENO);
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
      printf("\r\033[2K\033[90m  %s %.*s\033[0m\r\n",
        i == 2 ? "└" : "│",
        width > 6 ? width - 6 : 0,
        lines[i]);
    }

    printf("\r\033[2K");

    if (!done) {
      printf("\033[1;32m  %s %s\033[0m",
        spinner[frame++ % 10], activity);

      int column = width - (int)strlen(timer) + 1;

      if (column > 16)
        printf("\033[%dG\033[90m%s\033[0m", column, timer);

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

  if (logPath) printf("\033[1;32m         Log\033[0m %s\n", logPath);

  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}


/* repository helpers */
static int validName(const char *name) {
  return name && *name && strlen(name) < 64 && name[0] != '.' &&
    strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_+.-") == strlen(name) &&
    strcmp(name, "repo") != 0;
}

static int syncRepo(void) {
  mkdir("/var/log/gpkg", 0755);
  const char *syncLog = "/var/log/gpkg/.sync.log";
  puts(":: Synchronizing package database...");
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
  if (access(PORTS, R_OK | X_OK) == 0) return 0;
  if (geteuid() != 0) {
    fprintf(stderr, "\033[1;31m       Error\033[0m package database unavailable; run gpkg sync as root\n");
    return -1;
  }
  return syncRepo();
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
    if (lstat(path, &st) == 0 && S_ISREG(st.st_mode)) printf(isatty(STDOUT_FILENO) ? "  \033[1;32m%s\033[0m\n" : "%s\n", entry->d_name);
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

static int pkgLoad(char *name, pkg *package) {
  char recipePath[1024];
  if (!validName(name)) return -1;
  snprintf(recipePath, sizeof(recipePath), PORTS "/%s/Pkgfile", name);
  if (access(recipePath, R_OK) != 0) return -1;
  if (!validName(name)) return -1;
  char command[1024];
  snprintf(
    command,
    sizeof(command),
    "bash -c 'set -e; . %s/%s/Pkgfile;"
    "echo \"$name\";"
    "echo \"$version\";"
    "printf \"%%s\\t\" \"${source[@]}\"; echo;"
    "echo \"${depends[@]}\"'",
    PORTS,
    name
  );

  FILE *pipe = popen(command, "r");
  if (pipe == NULL) { return -1; }
  readLine(pipe, package->name, sizeof(package->name));
  readLine(pipe, package->version, sizeof(package->version));
  readLine(pipe, package->source, sizeof(package->source));
  readLine(pipe, package->depends, sizeof(package->depends));
  if (pclose(pipe) != 0 || strcmp(name, package->name) != 0) return -1;

  return package->name[0] == '\0' ? -1 : 0;
}

static int fetch(char *url, char *dir) {
  char *argv[] = {"curl", "-fL", "-sS", "--retry", "5", "--retry-all-errors", "--retry-delay", "2", "-C", "-", "-O", url, NULL};
  return run(dir, argv, NULL);
}

static int build(pkg *package) {
  char workDir[256];
  char srcDir[512];
  char pkgDir[512];
  snprintf(workDir, sizeof(workDir), "%s/%s", WORK, package->name);
  snprintf(srcDir, sizeof(srcDir), "%s/src", workDir);
  snprintf(pkgDir, sizeof(pkgDir), "%s/pkg", workDir);

  char marker[512];
  snprintf(marker, sizeof(marker), "%s/.prepared", workDir);

  char *clean[] = {"rm", "-rf", workDir, NULL};
  char *makeDirs[] = {"mkdir", "-p", srcDir, pkgDir, NULL};

  char cachedVersion[32] = {0};
  FILE *cached = fopen(marker, "r");
  if (cached) {
    readLine(cached, cachedVersion, sizeof(cachedVersion));
    fclose(cached);
  }
  int rebuild = cleanBuild || strcmp(cachedVersion, package->version) != 0;

  if (rebuild) {
    printf("\033[1;32m   Preparing\033[0m build directory\n");
    if (rebuild && run(NULL, clean, NULL) != 0) return -1;
    if (run(NULL, makeDirs, NULL) != 0) return -1;
    char sources[sizeof(package->source)];
    memcpy(sources, package->source, sizeof(sources));
    char *rest = sources;
    char *url;

    while ((url = strtok_r(rest, "\t", &rest)) != NULL) {
      char *filename = strrchr(url, 47);
      filename = filename ? filename + 1 : url;
      if (!*filename) return -1;

      if (strstr(url, "://")) {
        printf("\033[1;32m Downloading\033[0m %s\n", filename);
        if (fetch(url, srcDir) != 0) return -1;
      } else {
        if (!strcmp(url, ".") || !strcmp(url, "..") || strchr(url, 47)) {
          fprintf(stderr, "\033[1;31m       Error\033[0m invalid local source: %s\n", url);
          return -1;
        }
        char localPath[1024];
        snprintf(localPath, sizeof(localPath), PORTS "/%s/%s", package->name, url);
        printf("\033[1;32m     Copying\033[0m %s\n", filename);
        char *copy[] = {"cp", "--", localPath, srcDir, NULL};
        if (run(NULL, copy, NULL) != 0) return -1;
      }

      const char *extensions[] = {
        ".tar", ".tar.gz", ".tar.xz", ".tar.bz2",
        ".tar.zst", ".tgz", ".txz", ".tbz2", NULL
      };

      for (int i = 0; extensions[i]; i++) {
        size_t len = strlen(filename);
        size_t ext = strlen(extensions[i]);
        if (len >= ext && !strcmp(filename + len - ext, extensions[i])) {
          char *extract[] = {"tar", "-xf", filename, NULL};
          printf("\033[1;32m  Extracting\033[0m %s\n", filename);
          if (run(srcDir, extract, NULL) != 0) return -1;
          break;
        }
      }
    }

    FILE *ready = fopen(marker, "w");
    if (!ready) return -1;
    fprintf(ready, "%s\n", package->version);
    fclose(ready);
  } else {
    printf("\033[1;32m    Resuming\033[0m %s %s\n", package->name, package->version);
  }

  char command[512];
  snprintf(
    command,
    sizeof(command),
    "set -e; . %s/%s/Pkgfile; build",
    PORTS,
    package->name
  );
  setenv("SRC", srcDir, 1);
  setenv("PKG", pkgDir, 1);
  char *script[] = {"bash", "-c", command, NULL};

  mkdir("/var/log/gpkg", 0755);

  char logPath[512];

  snprintf(
    logPath,
    sizeof(logPath),
    "/var/log/gpkg/%s.log",
    package->name
  );

  printf("\033[1;32m   Compiling\033[0m %s v%s\n", package->name, package->version);
  return run(srcDir, script, logPath);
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
  snprintf(path, sizeof(path), DB "/.versions/%s", p->name);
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
  snprintf(pkgDir, sizeof(pkgDir), "%s/%s/pkg", WORK, package->name);
  snprintf(manifestPath, sizeof(manifestPath), "%s/%s", DB, package->name);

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
    fprintf(stderr, "\033[1;31m       Error\033[0m %s is not installed\n", name);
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
  printf("\033[1;32m     Removed\033[0m %s\n", name);
  return 0;
}

static int installed(char *name) {
  char manifestPath[256];
  snprintf(manifestPath, sizeof(manifestPath), "%s/%s", DB, name);
  return access(manifestPath, F_OK) == 0;
}

#define MAX_TRANSACTION 1024

static pkg transaction[MAX_TRANSACTION];
static char visiting[MAX_TRANSACTION][64];
static int transactionCount = 0;
static const char *forcePackage = NULL;
static int visitingCount = 0;

static int resolve(char *name) {
  if (!validName(name)) return -1;
  if (installed(name) && (!forcePackage || strcmp(name, forcePackage))) return 0;
  for (int i = 0; i < transactionCount; i++)
    if (!strcmp(transaction[i].name, name)) return 0;
  for (int i = 0; i < visitingCount; i++) {
    if (!strcmp(visiting[i], name)) {
      fprintf(stderr, "\033[1;31m       Error\033[0m circular dependency: %s\n", name);
      return -1;
    }
  }
  if (visitingCount >= MAX_TRANSACTION) return -1;
  pkg package;
  if (pkgLoad(name, &package) != 0) {
    fprintf(stderr, "\033[1;31m       Error\033[0m package not found: %s\n", name);
    return -1;
  }
  strcpy(visiting[visitingCount++], name);
  char dependencies[512];
  strcpy(dependencies, package.depends);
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
  transaction[transactionCount++] = package;
  return 0;
}

static int install(char *name) {
  forcePackage = NULL;
  if (installed(name)) {
    printf("\033[1;32m   Installed\033[0m %s is already installed.\n", name);
    printf("\033[1;33m     Confirm\033[0m Force recompilation? [y/N] ");
    fflush(stdout);
    char answer[32];
    if (interrupted || !fgets(answer, sizeof(answer), stdin) || interrupted) return -1;
    if (answer[0] != 121 && answer[0] != 89) {
      puts("\033[1;32m        Done\033[0m Nothing to do.");
      return 0;
    }
    forcePackage = name;
    cleanBuild = 1;
  }
  transactionCount = visitingCount = 0;
  puts(":: Resolving dependencies...");
  if (resolve(name) != 0) return -1;
  if (!transactionCount) {
    puts("\033[1;32m        Done\033[0m Nothing to do.");
    return 0;
  }
  printf("\nPackages (%d)\n\n", transactionCount);
  for (int i = 0; i < transactionCount; i++)
    printf("  %-24s %s\n", transaction[i].name, transaction[i].version);
  printf("\n\033[1;33m     Confirm\033[0m Proceed with installation? [Y/n] ");
  fflush(stdout);
  char answer[32];
  if (interrupted || !fgets(answer, sizeof(answer), stdin) || interrupted) return -1;
  if (answer[0] != 10 && answer[0] != 121 && answer[0] != 89) {
    puts("\033[1;33m   Cancelled\033[0m Transaction cancelled.");
    return 0;
  }
  for (int i = 0; i < transactionCount; i++) {
    if (interrupted) return -1;
    pkg *p = &transaction[i];
    printf("\n\033[1;32m[%d/%d]\033[0m %s %s\n",
      i + 1, transactionCount, p->name, p->version);
    if (build(p) != 0 || installFiles(p) != 0) {
      fprintf(stderr, "\033[1;31m       Error\033[0m transaction failed at %s\n", p->name);
      return -1;
    }
  }
  puts("\n\033[1;32m        Done\033[0m Transaction completed successfully.");
  return 0;
}

static int infoPackage(char *name) {
  pkg package;
  char version[32];
  if (ensureRepo() != 0) return -1;
  if (pkgLoad(name, &package) != 0) {
    fprintf(stderr, "\033[1;31m       Error\033[0m %s: no such package\n", name);
    return -1;
  }
  printf("\033[1;32m        Name\033[0m %s\n", package.name);
  printf("\033[1;32m     Version\033[0m %s\n", package.version);
  printf("\033[1;32m      Source\033[0m %s\n", package.source);
  printf("\033[1;32m     Depends\033[0m %s\n", *package.depends ? package.depends : "none");
  printf("\033[1;32m   Installed\033[0m %s\n", installed(name) ? "yes" : "no");
  if (installed(name)) {
    printf("\033[1;32m       Local\033[0m %s\n", getVersion(name, version, sizeof(version)) == 0 ? version : "unknown");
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
    fprintf(stderr, "\033[1;33m     Warning\033[0m %s is not in the repository\n", name);
    return explicit ? -1 : 0;
  }
  if (pkgLoad(name, &package) != 0) return -1;
  if (getVersion(name, old, sizeof(old)) != 0) {
    fprintf(stderr, "\033[1;33m     Warning\033[0m %s has no recorded version\n", name);
    if (explicit) return install(name);
    return 0;
  }
  if (strverscmp(old, package.version) == 0) {
    if (explicit) return install(name);
    return 0;
  }
  if (strverscmp(old, package.version) > 0) return 0;
  printf("\033[1;32m      Update\033[0m %s %s -> %s\n", name, old, package.version);
  transactionCount = visitingCount = 0;
  char dependencies[512];
  strcpy(dependencies, package.depends);
  char *rest = dependencies;
  char *dep;
  while ((dep = strtok_r(rest, " \t", &rest)) != NULL) {
    if (resolve(dep) != 0) return -1;
  }
  printf("\033[1;33m     Confirm\033[0m Upgrade %s from %s to %s? [Y/n] ",
    name, old, package.version);
  fflush(stdout);
  char answer[32];
  if (interrupted || !fgets(answer, sizeof(answer), stdin) || interrupted) return -1;
  if (answer[0] != 10 && answer[0] != 121 && answer[0] != 89)
    return 0;
  for (int i = 0; i < transactionCount; i++) {
    pkg *p = &transaction[i];
    if (build(p) != 0 || installFiles(p) != 0) return -1;
  }
  if (build(&package) != 0) {
    fprintf(stderr, "\033[1;31m       Error\033[0m upgrade build failed\n");
    return -1;
  }
  puts("\033[1;32m       Built\033[0m Upgrade built successfully; staged files are ready.");
  return 0;
}

static int updatePackages(char *name) {
  if (syncRepo() != 0) return -1;
  if (name) return updateOne(name, 1);
  puts(":: Checking installed packages...");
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
  if (result == 0) puts("\033[1;32m        Done\033[0m Update check completed.");
  return result;
}

int main(int argc, char **argv) {
  if (argc > 1 &&
      (strcmp(argv[1], "sync") == 0 ||
       strcmp(argv[1], "install") == 0 ||
       strcmp(argv[1], "remove") == 0 ||
       strcmp(argv[1], "update") == 0) &&
      geteuid() != 0) {
    fprintf(stderr, "\033[1;31m       Error\033[0m you cannot perform this operation unless you are root\n");
    return 1;
  }

  if (argc > 1 && (!strcmp(argv[1], "install") ||
      !strcmp(argv[1], "remove") || !strcmp(argv[1], "sync") ||
      !strcmp(argv[1], "update"))) {
    if (lockDatabase() != 0) return 1;
  }

  struct sigaction sa = {0};
  sa.sa_handler = handleInterrupt;
  sa.sa_flags = 0;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, NULL);
  if (argc == 3 && strcmp(argv[1], "info") == 0)
    return infoPackage(argv[2]) != 0;

  if ((argc == 2 || argc == 3) && strcmp(argv[1], "update") == 0)
    return updatePackages(argc == 3 ? argv[2] : NULL) != 0;

  if (argc == 2 && strcmp(argv[1], "search") == 0)
    return listPackages(0, NULL) != 0;

  if (argc == 2 && strcmp(argv[1], "sync") == 0)
    return syncRepo() != 0;
  if (argc == 2 && strcmp(argv[1], "list") == 0)
    return listPackages(0, NULL) != 0;
  if (argc == 2 && strcmp(argv[1], "installed") == 0)
    return listPackages(1, NULL) != 0;
  if (argc == 3 && strcmp(argv[1], "search") == 0)
    return listPackages(0, argv[2]) != 0;
  if (argc >= 3 && strcmp(argv[1], "install") == 0 && ensureRepo() != 0)
    return 1;

  if (argc == 4 && strcmp(argv[1], "install") == 0) {
    if (strcmp(argv[2], "--clean") == 0) {
      cleanBuild = 1;
      return install(argv[3]) == 0 ? 0 : 1;
    }
    if (strcmp(argv[3], "--clean") == 0) {
      cleanBuild = 1;
      return install(argv[2]) == 0 ? 0 : 1;
    }
  }

  if (argc == 3 && strcmp(argv[1], "install") == 0) {
    return install(argv[2]) == 0 ? 0 : 1;
  }
  if (argc == 3 && strcmp(argv[1], "remove") == 0) {
    return removePackage(argv[2]) == 0 ? 0 : 1;
  }
  puts("\033[1;32mgpkg\033[0m - Source-based package manager\n");
  puts("\033[1mUsage\033[0m");
  puts("  gpkg <command> [options]\n");
  puts("\033[1mCommands\033[0m");
  puts("  \033[1;32msync                     \033[0m Synchronize package database");
  puts("  \033[1;32mupdate [package]         \033[0m Update installed packages");
  puts("  \033[1;32minstall [--clean] <pkg>  \033[0m Build and install a package");
  puts("  \033[1;32mremove <package>         \033[0m Remove an installed package");
  puts("  \033[1;32msearch [query]           \033[0m Search available packages");
  puts("  \033[1;32mlist                     \033[0m List available packages");
  puts("  \033[1;32minstalled                \033[0m List installed packages");
  puts("  \033[1;32minfo <package>           \033[0m Display package information");
  puts("  \033[1;32m--help                   \033[0m Display this help menu");
  if (argc == 1 || (argc == 2 && !strcmp(argv[1], "--help"))) return 0;
  return 1;
}

