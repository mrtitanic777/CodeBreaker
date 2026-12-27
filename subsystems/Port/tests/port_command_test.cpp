// port/port_command.hpp from end to end: a small program written as in 1985 -- no prototypes, int for a pointer's place, types left
// out, a file in text mode -- is ported with the compiler this computer has, built and run.
#include "port/port_command.hpp"

#include "base/cache.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "port/tool_compilers.hpp"

using namespace cb;
namespace tool = cb::port::tool;

namespace {

constexpr const char* kMain = R"(#include <STDIO.H>
#include "item.h"
extern char *copy();
struct item *head;

add(name, n)
char *name;
{
	register struct item *p;

	for (p = head; p; p = p->next)
		if (strcmp(p->name, name) == 0) {
			p->count += n;
			return(p->count);
		}
	p = (struct item *)malloc(sizeof(struct item));
	p->name = copy(name);
	p->count = n;
	p->next = head;
	head = p;
	return(n);
}

main(argc, argv)
int argc;
char *argv[];
{
	FILE *f;
	char line[80];
	struct item *p;

	add("ONE", 30000);
	add("TWO", 2);
	printf("%d\n", add("ONE", 30000));
	f = fopen("SUB\\LIST.TXT", "w");
	for (p = head; p; p = p->next)
		fprintf(f, "%s=%d\n", p->name, p->count);
	fclose(f);
	f = fopen("sub\\list.txt", "r");
	while (fgets(line, 80, f))
		printf("%d %s", strlen(line), line);
	exit(3);
}
)";

constexpr const char* kItem = "struct item { struct item *next; char *name; int count; };\r\n\x1A\x1A";

constexpr const char* kCopy = R"(char *copy(s)
char *s;
{
	extern char *malloc(), *strcpy();
	return(strcpy(malloc(strlen(s) + 1), s));
}
)";

struct Place {
    fs::ScopedTempDir dir{"cb-port-command"};
    base::cache::Cache cache{base::cache::Config{.state_dir = dir.path() / "state", .shared_dir = dir.path() / "shared"}};
    std::filesystem::path config = std::filesystem::path(CB_SOURCE_DIR).parent_path() / "config" / "port";

    tool::PortEnvironment environment() {
        tool::PortEnvironment e;
        e.data = config;
        e.results = &cache;
        e.jobs = 2;
        return e;
    }
    bool has_compiler() const {
        const tool::Compilers all = tool::load_compilers(config / "compilers.json", dir.path() / "none.json");
        for (const char* name : {"gcc", "clang"})
            if (tool::find_compiler(all.at(name).find)) return true;
        return false;
    }
};

}  // namespace

CB_TEST("port.command.old_program_runs", [] {
    Place at;
    if (!at.has_compiler()) throw testing::Skipped("needs gcc or clang");
    const std::filesystem::path in = at.dir.path() / "in", to = at.dir.path() / "out";
    fs::write_text(in / "MAIN.C", kMain);
    fs::write_text(in / "ITEM.H", kItem);   // (as a DOS disk has it: capitals, \r\n, a Ctrl-Z at its end)
    fs::write_text(in / "copy.c", kCopy);
    tool::Options o = tool::parse_options({fs::to_text(in), fs::to_text(to), "--runtime", "dos_msc3"});
    o.compiler.clear();
    const tool::PortOutcome done = tool::port_program(o, at.environment());
    if (!done.built) testing::record_failure(__FILE__, __LINE__, fs::read_text(to / "PORT.md"));
    CB_CHECK_EQ(done.files, std::size_t{2});
    CB_CHECK_EQ(done.errors, std::size_t{0});
    CB_CHECK_EQ(fs::read_text(in / "MAIN.C"), std::string(kMain));   // read, never written
    CB_CHECK(std::filesystem::is_regular_file(to / "build.sh"));
    if (!done.built) return;

    std::filesystem::create_directories(to / "sub");
    process::ProcessSpec run;
    run.argv = {fs::to_text(done.program)};
    run.cwd = to;
    const process::ProcessResult r = process::run(run);
    // an int of 16 bits: 30000 + 30000 is -5536; the lines' own ends as DOS's library made them
    CB_CHECK_EQ(text::replace_all(std::string(reinterpret_cast<const char*>(r.out.data()), r.out.size()), "\r", ""), std::string("-5536\n6 TWO=2\n10 ONE=-5536\n"));
    CB_CHECK_EQ(r.exit_code, 3u);
    CB_CHECK_EQ(fs::read_text(std::filesystem::exists(to / "sub/LIST.TXT") ? to / "sub/LIST.TXT" : to / "sub/list.txt"), std::string("TWO=2\r\nONE=-5536\r\n"));
});

CB_TEST("port.command.what_it_refuses", [] {
    Place at;
    const std::filesystem::path in = at.dir.path() / "in";
    std::filesystem::create_directories(in);
    const auto port = [&](const std::string& source, const std::string& runtime) {
        return tool::port_program(tool::parse_options({source, fs::to_text(at.dir.path() / "out"), "--runtime", runtime}), at.environment());
    };
    CB_CHECK_THROWS_AS(NotFoundError, (void)port(fs::to_text(at.dir.path() / "none"), "dos_msc3"));
    CB_CHECK_THROWS_AS(UsageError, (void)port(fs::to_text(in), "dos_msc3"));        // no C in it
    fs::write_text(in / "a.c", "main() { }\n");
    CB_CHECK_THROWS_AS(UsageError, (void)port(fs::to_text(in), "dos_none"));        // no such runtime
});
