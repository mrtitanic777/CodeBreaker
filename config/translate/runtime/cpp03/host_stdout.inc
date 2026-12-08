	// System.out and System.err for a build on the host (the conformance suite's: translate conform): the converted program prints as Java does.
	// The console runtime's JavaRT.h has stubs that write nothing; this replaces them in the copy the suite builds, and nothing else.
	struct _PrintStream {
		FILE* _f;
		explicit _PrintStream(FILE* f) : _f(f) {}
		void print(bool v) { std::fputs(v ? "true" : "false", _f); }
		void print(char v) { std::fputc(v, _f); }
		void print(unsigned char v) { std::fputc(v, _f); }              // (a Java char)
		void print(signed char v) { std::fprintf(_f, "%d", (int)v); }   // (a Java byte)
		void print(short v) { std::fprintf(_f, "%d", (int)v); }
		void print(int v) { std::fprintf(_f, "%d", v); }
		void print(unsigned v) { std::fprintf(_f, "%u", v); }
		void print(long v) { std::fprintf(_f, "%ld", v); }
		void print(long long v) { std::fprintf(_f, "%lld", v); }
		void print(float v) { std::fputs(cbjNumberText(v, true).c_str(), _f); }
		void print(double v) { std::fputs(cbjNumberText(v, false).c_str(), _f); }
		void print(const char* v) { std::fputs(v ? v : "null", _f); }
		void print(const std::string& v) { std::fputs(v.c_str(), _f); }
		void print(StringBuilder* v) { print(v ? v->toString() : JavaString("null")); }   // println(sb.reverse()): its text, not its address
		template<class T> void print(const T& v) { std::ostringstream o; o << v; std::fputs(o.str().c_str(), _f); }
		template<class T> void println(const T& v) { print(v); std::fputc('\n', _f); }
		void println() { std::fputc('\n', _f); }
	};
	static _PrintStream out(stdout);
	static _PrintStream err(stderr);
