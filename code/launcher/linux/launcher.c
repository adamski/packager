// First part of a Linux installer. Statically linked, so it starts on any x86-64 distribution. It starts the wizard
// that follows it in the file and, when a system library is missing or too old, says so in a dialog: the dynamic
// loader only writes to a terminal, which nobody sees after a double-click.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

// Matches Installer::Linux::Trailer.
struct Trailer
{
	uint64_t wizard_offset, payload_offset, payload_size, metadata_size;
	char glibc[16];		// the oldest version the wizard runs on
	char magic[8];
};

static int Try(char * const * args)
{
	pid_t pid = fork();
	if (!pid)
	{
		int null = open("/dev/null", O_WRONLY);
		dup2(null, 1);
		dup2(null, 2);
		execvp(args[0], args);
		_exit(127);
	}
	int status = 0;
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
	return WIFEXITED(status) ? WEXITSTATUS(status) : 127;
}

static void Show(const char * message)
{
	fprintf(stderr, "%s\n", message);
	char * const zenity[] = { "zenity", "--error", "--no-markup", "--width=480", "--title=Setup", "--text", (char *)message, NULL };
	char * const kdialog[] = { "kdialog", "--title", "Setup", "--error", (char *)message, NULL };
	char * const xmessage[] = { "xmessage", "-center", (char *)message, NULL };
	if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) return;
	// Exit codes below 126 mean the dialog ran, however it was closed.
	if (Try(zenity) < 126 || Try(kdialog) < 126) return;
	Try(xmessage);
}

static int HasTool(const char * name)
{
	const char * folders[] = { "/usr/bin/", "/bin/", "/usr/sbin/" };
	char path[256];
	for (int i = 0; i < 3; ++i)
	{
		snprintf(path, sizeof(path), "%s%s", folders[i], name);
		if (!access(path, X_OK)) return 1;
	}
	return 0;
}

// Copies the word starting at text, up to one of the characters in end.
static void Word(char * output, size_t size, const char * text, const char * end)
{
	size_t length = strcspn(text, end);
	if (length >= size) length = size - 1;
	memcpy(output, text, length);
	output[length] = 0;
}

static const char * AptPackage(const char * library)
{
	static const char * const names[][2] =
	{
		{ "libcurl.so.4", "libcurl4" }, { "libdbus-1.so.3", "libdbus-1-3" }, { "libEGL.so.1", "libegl1" }, { "libGLESv2.so.2", "libgles2" },
		{ "libX11.so.6", "libx11-6" }, { "libX11-xcb.so.1", "libx11-xcb1" }, { "libxcb.so.1", "libxcb1" },
		{ "libxkbcommon.so.0", "libxkbcommon0" }, { "libxkbcommon-x11.so.0", "libxkbcommon-x11-0" }
	};
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) if (!strcmp(names[i][0], library)) return names[i][1];
	return NULL;
}

// The output of a program, or an empty string.
static void Read(char * output, size_t size, const char * program, const char * argument, int trace)
{
	int fds[2];
	size_t used = 0;
	output[0] = 0;
	if (pipe(fds)) return;
	pid_t pid = fork();
	if (!pid)
	{
		dup2(fds[1], 1);
		dup2(open("/dev/null", O_WRONLY), 2);
		if (trace) setenv("LD_TRACE_LOADED_OBJECTS", "1", 1);
		execlp(program, program, argument, NULL);
		_exit(127);
	}
	close(fds[1]);
	for (ssize_t count; used + 1 < size && (count = read(fds[0], output + used, size - 1 - used)) > 0;) used += (size_t)count;
	output[used] = 0;
	close(fds[0]);
	waitpid(pid, NULL, 0);
}

static void Append(char * output, size_t size, const char * format, const char * text)
{
	const size_t used = strlen(output);
	snprintf(output + used, size - used, format, text);
}

static int IsSystemTooOld(const char * glibc)
{
	char text[64], present[32] = "", message[600] = "";
	Read(text, sizeof(text), "getconf", "GNU_LIBC_VERSION", 0);
	if (!strncmp(text, "glibc ", 6)) Word(present, sizeof(present), text + 6, " \n");
	if (!present[0] || strverscmp(glibc, present) <= 0) return 0;
	Append(message, sizeof(message), "This program needs a newer version of Linux.\n\nIt needs glibc %s or later", glibc);
	Append(message, sizeof(message), ", and this system has %s. That is part of the system and cannot be updated separately. "
		"Upgrade to a newer release of your distribution, then run setup again.", present);
	Show(message);
	return 1;
}

// The loader reports a missing library only on stderr.
static void ExplainMissingLibraries(const char * wizard, const char * errors)
{
	char text[16384], message[2400] = "", libraries[600] = "", packages[900] = "";

	// One line per library, "name => not found" for the missing ones.
	const int apt = HasTool("apt-get"), dnf = HasTool("dnf"), zypper = HasTool("zypper");
	Read(text, sizeof(text), wizard, NULL, 1);
	for (char * line = strtok(text, "\n"); line; line = strtok(NULL, "\n"))
	{
		char name[160];
		if (!strstr(line, "=> not found")) continue;
		Word(name, sizeof(name), line + strspn(line, " \t"), " ");
		Append(libraries, sizeof(libraries), libraries[0] ? ", %s" : "%s", name);
		if (apt && AptPackage(name)) Append(packages, sizeof(packages), " %s", AptPackage(name));
		else if (dnf || zypper) Append(packages, sizeof(packages), " '%s()(64bit)'", name);
	}
	if (libraries[0])
	{
		Append(message, sizeof(message), "Setup needs system libraries that are not installed: %s\n\n", libraries);
		if (packages[0]) Append(message, sizeof(message), apt ? "Install them from a terminal with:\n\nsudo apt install%s" : dnf ? "Install them from a terminal with:\n\nsudo dnf install%s"
			: "Install them from a terminal with:\n\nsudo zypper install%s", packages);
		else Append(message, sizeof(message), "Install the packages that provide them with your software manager.%s", "");
		Append(message, sizeof(message), "\n\nThen run setup again.%s", "");
	}
	else Append(message, sizeof(message), "Setup could not start.\n\n%.900s", errors);
	Show(message);
}

int main(int argc, char ** argv)
{
	(void)argc;
	struct Trailer trailer;
	struct stat info;
	int file = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
	if (file < 0 || fstat(file, &info) || info.st_size < (off_t)sizeof(trailer)
		|| pread(file, &trailer, sizeof(trailer), info.st_size - (off_t)sizeof(trailer)) != (ssize_t)sizeof(trailer)
		|| memcmp(trailer.magic, "RFXSETUP", 8) || trailer.wizard_offset >= trailer.payload_offset
		|| trailer.payload_offset + trailer.payload_size + trailer.metadata_size + sizeof(trailer) != (uint64_t)info.st_size)
	{
		Show("This installer is incomplete. Download it again.");
		return 1;
	}

	// Checked first, because the dynamic loader exits with 1 on an old system, like the wizard can.
	trailer.glibc[sizeof(trailer.glibc) - 1] = 0;
	if (IsSystemTooOld(trailer.glibc)) return 1;

	// In memory: a temporary folder can be mounted without permission to run programs.
	int wizard = memfd_create("setup", 0);
	char buffer[65536];
	for (off_t at = (off_t)trailer.wizard_offset; at < (off_t)trailer.payload_offset;)
	{
		size_t wanted = (size_t)(trailer.payload_offset - (uint64_t)at);
		ssize_t count = pread(file, buffer, wanted < sizeof(buffer) ? wanted : sizeof(buffer), at);
		if (count <= 0 || write(wizard, buffer, (size_t)count) != count)
		{
			Show("Setup could not start: not enough memory.");
			return 1;
		}
		at += count;
	}
	char self[4096] = "", path[64];
	if (readlink("/proc/self/exe", self, sizeof(self) - 1) <= 0) return 1;
	setenv("REFLEX_SETUP_PACKAGE", self, 1);
	snprintf(path, sizeof(path), "/proc/self/fd/%d", wizard);

	int errors[2];
	if (pipe(errors)) return 1;
	pid_t pid = fork();
	if (!pid)
	{
		dup2(errors[1], 2);
		close(errors[0]);
		close(errors[1]);
		execv(path, argv);
		_exit(126);
	}
	close(errors[1]);
	char start[4096] = "";
	size_t used = 0;
	for (ssize_t count; (count = read(errors[0], buffer, sizeof(buffer))) > 0 || (count < 0 && errno == EINTR);)
	{
		if (count < 0) continue;
		size_t copy = sizeof(start) - 1 - used;
		if (copy > (size_t)count) copy = (size_t)count;
		memcpy(start + used, buffer, copy);
		used += copy;
		if (write(2, buffer, (size_t)count) < 0) {}
	}
	int status = 0;
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
	const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
	// 126 and 127 come from exec and the dynamic loader, before the wizard runs.
	if (code == 126 || code == 127) ExplainMissingLibraries(path, start);
	else if (WIFSIGNALED(status))
	{
		char message[4600];
		snprintf(message, sizeof(message), "Setup stopped unexpectedly (signal %d). You can run it again.\n\n"
			"To install without the wizard, run this in a terminal:\n\n\"%s\" --silent", WTERMSIG(status), self);
		Show(message);
	}
	return code;
}
