#define _GNU_SOURCE
#include "../src/dm_session.c"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static void create_test_authority(const char *path, const char *display) {
    int authority_fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    assert(authority_fd >= 0);
    assert(close(authority_fd) == 0);

    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        execl("/usr/bin/xauth", "xauth", "-f", path, "add", display,
              "MIT-MAGIC-COOKIE-1",
              "0123456789abcdef0123456789abcdef", (char *)NULL);
        _exit(127);
    }

    int status;
    while (waitpid(pid, &status, 0) < 0) {
        assert(errno == EINTR);
    }
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static void assert_authority_can_be_extracted(const char *path,
                                             const char *output_path,
                                             const char *display) {
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        execl("/usr/bin/xauth", "xauth", "-f", path, "extract", output_path,
              display, (char *)NULL);
        _exit(127);
    }

    int status;
    while (waitpid(pid, &status, 0) < 0) {
        assert(errno == EINTR);
    }
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);

    struct stat info;
    assert(stat(output_path, &info) == 0);
    assert(S_ISREG(info.st_mode) && info.st_size > 0);
}

int main(int argc, char **argv) {
    assert(argc == 2);

    char home_template[4096];
    snprintf(home_template, sizeof(home_template), "%s/xauthority-XXXXXX", argv[1]);
    char *home = mkdtemp(home_template);
    assert(home != NULL);

    char victim_path[4096];
    snprintf(victim_path, sizeof(victim_path), "%s/victim", home);
    int victim_fd = open(victim_path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    assert(victim_fd >= 0);
    assert(write(victim_fd, "protected", 9) == 9);
    assert(fchmod(victim_fd, 0644) == 0);
    assert(close(victim_fd) == 0);

    char auth_path[4096];
    snprintf(auth_path, sizeof(auth_path), "%s/.Xauthority", home);
    assert(symlink(victim_path, auth_path) == 0);

    char staged_path[4096];
    snprintf(staged_path, sizeof(staged_path), "%s/staged", home);
    int staged_fd = open(staged_path, O_RDWR | O_CREAT | O_EXCL, 0600);
    assert(staged_fd >= 0);
    assert(write(staged_fd, "cookie-data", 11) == 11);

    int home_fd = open(home, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    assert(home_fd >= 0);
    assert(install_auth_file_fd(home_fd, staged_fd, getuid(), getgid()) == 0);

    struct stat info;
    assert(lstat(auth_path, &info) == 0 && S_ISREG(info.st_mode));
    assert(info.st_uid == getuid() && info.st_gid == getgid());
    assert((info.st_mode & 0777) == 0600);

    char contents[32] = {0};
    int installed_fd = open(auth_path, O_RDONLY | O_NOFOLLOW);
    assert(installed_fd >= 0);
    assert(read(installed_fd, contents, sizeof(contents)) == 11);
    assert(memcmp(contents, "cookie-data", 11) == 0);
    close(installed_fd);

    memset(contents, 0, sizeof(contents));
    victim_fd = open(victim_path, O_RDONLY | O_NOFOLLOW);
    assert(victim_fd >= 0);
    assert(read(victim_fd, contents, sizeof(contents)) == 9);
    assert(memcmp(contents, "protected", 9) == 0);
    assert(fstat(victim_fd, &info) == 0);
    assert(info.st_uid == getuid() && info.st_gid == getgid());
    assert((info.st_mode & 0777) == 0644);

    close(victim_fd);
    close(staged_fd);

    char source_path[4096];
    snprintf(source_path, sizeof(source_path), "%s/source", home);
    create_test_authority(source_path, ":0");

    char merged_stage_path[4096];
    snprintf(merged_stage_path, sizeof(merged_stage_path), "%s/merged-stage", home);
    create_test_authority(merged_stage_path, ":1");
    staged_fd = open(merged_stage_path, O_RDONLY | O_NOFOLLOW);
    assert(staged_fd >= 0);

    struct stat old_stage_info;
    assert(fstat(staged_fd, &old_stage_info) == 0);
    assert(merge_xauth_stage(home_fd, home, "merged-stage", source_path,
                             &staged_fd) == 0);
    assert(staged_fd >= 0);

    struct stat merged_stage_info;
    assert(fstat(staged_fd, &merged_stage_info) == 0);
    assert(merged_stage_info.st_ino != old_stage_info.st_ino);

    assert(install_auth_file_fd(home_fd, staged_fd, getuid(), getgid()) == 0);
    char extracted_path[4096];
    snprintf(extracted_path, sizeof(extracted_path), "%s/extracted", home);
    assert_authority_can_be_extracted(auth_path, extracted_path, ":0");
    assert_authority_can_be_extracted(auth_path, extracted_path, ":1");

    close(staged_fd);
    close(home_fd);
    unlink(auth_path);
    unlink(merged_stage_path);
    unlink(source_path);
    unlink(extracted_path);
    unlink(victim_path);
    rmdir(home);
    return 0;
}
