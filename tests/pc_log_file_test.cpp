// The Android log file (android/pc_log_file.h): every line reaches the file the
// launcher reads, the size stays bounded, and the newest lines survive.

#include "android/pc_log_file.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <unistd.h>

namespace {

void check(bool condition, const char* message)
{
	if (!condition) {
		std::fprintf(stderr, "FAIL: %s\n", message);
		std::exit(1);
	}
}

std::string readAll(const std::string& path)
{
	std::ifstream in(path, std::ios::binary);
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}

void write(PcLogFile& log, const std::string& text) { log.write(text.data(), text.size()); }

} // namespace

int main()
{
	char dir[] = "/tmp/pc_log_file_test.XXXXXX";
	check(mkdtemp(dir) != nullptr, "scratch folder");
	const std::string path = std::string(dir) + "/pikmin.log";

	std::ofstream(path) << "previous session\n";
	{
		static PcLogFile log;
		write(log, "before open\n");
		check(readAll(path) == "previous session\n", "nothing is written before open");
		check(log.open(path.c_str()), "open");
		write(log, "first\n");
		write(log, "second\n");
		check(readAll(path) == "first\nsecond\n", "a new session starts an empty log");
	}
	{
		static PcLogFile log;
		const off_t limit = 64 * 1024;
		check(log.open(path.c_str(), limit), "open with a limit");
		std::string all;
		for (int i = 0; i < 20000; ++i) {
			const std::string line = "line " + std::to_string(i) + "\n";
			write(log, line);
			all += line;
			// Checked often enough to land on both sides of every cut.
			if (i % 97 == 0) {
				const std::string text = readAll(path);
				check(text.size() <= size_t(limit), "the log never passes the limit");
				check(all.size() < size_t(limit / 4) || text.size() >= size_t(limit / 4), "a quarter is kept");
				check(all.compare(all.size() - text.size(), text.size(), text) == 0, "the newest lines are kept, in order");
			}
		}
	}
	{
		static PcLogFile log;
		check(!log.open((std::string(dir) + "/missing/pikmin.log").c_str()), "a folder that is not there");
		write(log, "ignored\n");
	}

	unlink(path.c_str());
	rmdir(dir);
	std::puts("pc_log_file_test: OK");
	return 0;
}
