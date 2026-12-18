// java.lang.Thread on the PC: a real std::thread per start(), as in Java. The program ends when its last
// non-daemon thread does (the generated main waits: cbjThreadsWait). The game creates its window and GL
// context on the thread that calls Display.create(), so rendering stays on that one thread.
#ifndef THREAD_H
#define THREAD_H
#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include "Runnable.h"
#include "JArray.h"          // the heap hooks: a started thread attaches to the collector

namespace cbj_threads {
	inline std::mutex& lock() { static std::mutex m; return m; }
	inline std::condition_variable& done() { static std::condition_variable c; return c; }
	inline int& live() { static int n = 0; return n; }               // running non-daemon threads
}

class Thread : public Runnable {
protected:
	Runnable* _target;   // `new Thread(runnable)`'s runnable, or 0 for a Thread subclass
	bool _daemon;
	std::atomic<bool> _alive;
	std::thread _t;
	std::string _name;
	static void _entry(Thread* t) {
		cbjAttachThread();                       // the collector scans this thread's stack from here on,
		cbjThreadStarting(-1);                   // so collections need not wait for it any more
		t->run();
		t->_alive = false;
		if (!t->_daemon) {
			std::lock_guard<std::mutex> g(cbj_threads::lock());
			--cbj_threads::live();
			cbj_threads::done().notify_all();
		}
	}
public:
	Thread() : _target(0), _daemon(false), _alive(false) {}
	Thread(const std::string& n) : _target(0), _daemon(false), _alive(false), _name(n) {}
	template<class R> Thread(R* r) : _target(r), _daemon(false), _alive(false) {}
	template<class R> Thread(R* r, const std::string& n) : _target(r), _daemon(false), _alive(false), _name(n) {}
	virtual ~Thread() { if (_t.joinable()) _t.detach(); }
	virtual void run() { if (_target) _target->run(); }
	virtual void start() {
		if (_alive || _t.joinable()) return;
		_alive = true;
		if (!_daemon) {
			std::lock_guard<std::mutex> g(cbj_threads::lock());
			++cbj_threads::live();
		}
		// Until the new thread runs, this object and std::thread's state are reachable only through the OS thread's start
		// argument, which the collector does not see: collections wait for _entry.
		cbjThreadStarting(1);
		try {
			_t = std::thread(_entry, this);
		} catch (...) {
			cbjThreadStarting(-1);
			throw;
		}
	}
	void setDaemon(bool d) { _daemon = d; }
	bool isDaemon() const { return _daemon; }
	void setName(const std::string& n) { _name = n; }
	std::string getName() const { return _name; }
	void setPriority(int) {}
	void interrupt() {}
	void join(...) { if (_t.joinable() && _t.get_id() != std::this_thread::get_id()) _t.join(); }
	static void dumpStack() {}
	void stop() {}
	void suspend() {}
	void resume() {}
	bool isAlive() { return _alive; }
	static void sleep(long long ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms < 0 ? 0 : ms)); }
	static void yield() { std::this_thread::yield(); }
};

// main(): wait for every non-daemon thread, as the JVM does before it exits
inline void cbjThreadsWait() {
	std::unique_lock<std::mutex> g(cbj_threads::lock());
	cbj_threads::done().wait(g, [] { return cbj_threads::live() == 0; });
}
#endif // THREAD_H
