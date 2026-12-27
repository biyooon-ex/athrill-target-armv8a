/*
 * What a 32-bit program asks of the kernel and of the processor: threads,
 * signals, page faults, new processes, new code and calculations. Whatever the
 * order, the right numbers are always the same ones, so the output is too.
 *   user32 [rounds]
 */
#include <arm_neon.h>
#include <atomic>
#include <cmath>
#include <csetjmp>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <condition_variable>
#include <stdexcept>
#include <string>
#include <map>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

static int rounds = 1;
static const int THREADS = 8;
static const size_t PAGE = 4096;

static void must(bool condition, const char *what)
{
	if (!condition) {
		std::perror(what);
		std::exit(1);
	}
}

template <typename Body> static void in_threads(Body body)
{
	std::vector<std::thread> threads;

	for (int i = 0; i < THREADS; i++) {
		threads.emplace_back(body, i);
	}
	for (auto &thread : threads) {
		thread.join();
	}
}

static void machine(void)
{
	struct utsname name;
	unsigned long caps = getauxval(AT_HWCAP);

	uname(&name);
	std::printf("machine: %s, pointers of %zu bytes, neon %d, vfpv4 %d, idiv %d, crc32 %d\n", name.machine, sizeof(void *),
		(caps >> 12) & 1 ? 1 : 0, (caps >> 16) & 1 ? 1 : 0, (caps >> 17) & 3 ? 1 : 0,
		(getauxval(AT_HWCAP2) >> 4) & 1 ? 1 : 0);
}

/* LDREX, LDREXB, LDREXH and LDREXD from all threads at once */
static void atomics(void)
{
	std::atomic<uint8_t> a{0};
	std::atomic<uint16_t> b{0};
	std::atomic<uint32_t> c{0};
	std::atomic<uint64_t> d{0};
	long plain = 0;
	std::mutex mutex;
	int count = 2000 * rounds;

	in_threads([&](int) {
		for (int i = 0; i < count; i++) {
			a++;
			b++;
			c++;
			d += 0x100000001ULL;
			std::lock_guard<std::mutex> lock(mutex);
			plain++;
		}
	});
	uint32_t all = THREADS * count;
	std::printf("atomics: lost %d %d %d %d, with the mutex %ld\n", (uint8_t)all - a, (uint16_t)all - b, (int)(all - c),
		(int)(all * 0x100000001ULL != d), (long)all - plain);
}

/* LDRD and STRD at a multiple of 8: both words are of the same time. */
static void pairs(void)
{
	alignas(8) static uint32_t words[2];
	std::atomic<int> wrong{0};

	in_threads([&](int n) {
		for (int i = 0; i < 20000 * rounds; i++) {
			register uint32_t a __asm__("r2") = n * 1000000 + i;
			register uint32_t b __asm__("r3") = a;

			if (n < 4) {
				__asm__ volatile("strd %0, %1, [%2]" :: "r"(a), "r"(b), "r"(words) : "memory");
			}
			else {
				__asm__ volatile("ldrd %0, %1, [%2]" : "=r"(a), "=r"(b) : "r"(words) : "memory");
				wrong += a != b;
			}
		}
	});
	std::printf("pairs: %d of two times\n", wrong.load());
}

static thread_local uint32_t own = 5;
static thread_local std::string text = "start";

static void thread_local_data(void)
{
	std::atomic<int> wrong{0};

	in_threads([&](int n) {
		wrong += (own != 5) || (text != "start");
		for (int i = 0; i < 500 * rounds; i++) {
			own += n;
			text = std::to_string(n);
			if (i % 50 == 0) {
				std::this_thread::yield();
			}
			wrong += (own != 5U + n * (i + 1)) || (text != std::to_string(n));
		}
	});
	std::printf("thread's own data: %d wrong\n", wrong.load());
}

static void queue(void)
{
	std::mutex mutex;
	std::condition_variable changed;
	std::vector<int> items;
	long sum = 0;
	int count = 300 * rounds;

	in_threads([&](int n) {
		for (int i = 1; i <= count; i++) {
			std::unique_lock<std::mutex> lock(mutex);
			if (n % 2) {
				changed.wait(lock, [&] { return !items.empty(); });
				sum += items.back();
				items.pop_back();
			}
			else {
				items.push_back(i);
				changed.notify_one();
			}
		}
	});
	std::printf("queue: %ld too much\n", sum - (long)THREADS / 2 * count * (count + 1) / 2);
}

static volatile sig_atomic_t ticks;

static void tick(int)
{
	uint32x4_t v = vdupq_n_u32(0xFFFFFFFFU);

	/* The handler uses every register that the calculation has. */
	__asm__ volatile("vmov q0, %q0\n vmov q5, %q0\n vmov q9, %q0\n vmov q15, %q0\n vmsr fpscr, %1" :
		: "w"(v), "r"(0x03C00000U) : "q0", "q5", "q9", "q15", "cc");
	ticks = ticks + 1;
}

static uint32_t calculate(int n)
{
	float32x4_t v = { 1.0F, 1.5F, 2.0F, 2.5F };
	float32x4_t k = vdupq_n_f32(1.0F + n * 0.001F);
	uint32x4_t s = vdupq_n_u32(n);
	double x = 0.5 + n;
	uint64_t hash = 1469598103934665603ULL;

	for (int i = 1; i <= 3000; i++) {
		v = vmlaq_f32(v, k, vrecpeq_f32(vaddq_f32(v, k)));
		s = veorq_u32(vmulq_n_u32(s, 1664525U), vreinterpretq_u32_f32(v));
		x = std::sqrt(x * x + i) / (1.0 + std::sin(x) * 0.25);
		uint64_t bits;
		std::memcpy(&bits, &x, 8);
		hash = (hash ^ bits ^ (hash / (i + 7U)) ^ (uint64_t)((int64_t)hash % -(i + 11))) * 1099511628211ULL;
	}
	return vgetq_lane_u32(s, 0) ^ vgetq_lane_u32(s, 3) ^ (uint32_t)hash ^ (uint32_t)(hash >> 32);
}

/* Threads, a timer's signals and calculations of VFP, Neon and long division */
static void calculations(void)
{
	uint32_t expected[THREADS];
	std::atomic<int> wrong{0};
	struct sigaction action = {};
	struct itimerval timer = { { 0, 1000 }, { 0, 1000 } };
	struct itimerval off = {};

	for (int i = 0; i < THREADS; i++) {
		expected[i] = calculate(i);
	}
	action.sa_handler = tick;
	action.sa_flags = SA_RESTART;
	must(sigaction(SIGALRM, &action, NULL) == 0, "sigaction");
	setitimer(ITIMER_REAL, &timer, NULL);
	in_threads([&](int n) {
		for (int i = 0; i < 4 * rounds; i++) {
			wrong += calculate(n) != expected[n];
		}
	});
	while (ticks == 0) {
	}
	setitimer(ITIMER_REAL, &off, NULL);
	std::printf("calculations: %08x %08x, %d other results, with signals\n", expected[1], expected[7], wrong.load());
}

static uint8_t *page;
static int faults;

static void on_fault(int, siginfo_t *info, void *)
{
	faults++;
	must(mprotect((void *)((uintptr_t)info->si_addr & ~(PAGE - 1)), PAGE, PROT_READ | PROT_WRITE) == 0, "mprotect");
}

/* A page that is not there: single words, lists, doubles and Neon structures over the edge */
static void page_faults(void)
{
	struct sigaction action = {};
	struct sigaction old;
	uint32_t source[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
	uint32_t result[8];
	int wrong = 0;

	action.sa_sigaction = on_fault;
	action.sa_flags = SA_SIGINFO;
	must(sigaction(SIGSEGV, &action, &old) == 0, "sigaction");
	page = (uint8_t *)mmap(NULL, 3 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	must(page != MAP_FAILED, "mmap");
	for (int i = 0; i < 5; i++) {
		uint32_t *at = (uint32_t *)(page + PAGE - 16);

		std::memset(result, 0, sizeof result);
		must(mprotect(page + PAGE, PAGE, PROT_NONE) == 0, "mprotect");
		switch (i) {
		case 0:
			__asm__ volatile("ldm %1, {r4-r6, r8-r12}\n stm %0, {r4-r6, r8-r12}" :: "r"(at), "r"(source)
				: "r4", "r5", "r6", "r8", "r9", "r10", "r11", "r12", "memory");
			break;
		case 1:
			__asm__ volatile("vldm %1, {d8-d11}\n vstm %0, {d8-d11}" :: "r"(at), "r"(source)
				: "d8", "d9", "d10", "d11", "memory");
			break;
		case 2:
			__asm__ volatile("vld4.8 {d16-d19}, [%1]\n vst4.8 {d16-d19}, [%0]" :: "r"(at), "r"(source)
				: "d16", "d17", "d18", "d19", "memory");
			break;
		case 3: {
			uint32_t *p = at + 3;
			uint8_t *q = (uint8_t *)p + 2;
			uint32_t word = 0x44332211U;
			__asm__ volatile("str %1, [%0]" :: "r"(q), "r"(word) : "memory");
			std::memcpy(&word, q, 4);
			wrong += word != 0x44332211U;
			std::memcpy(at, source, sizeof source);
			break;
		}
		default:
			at[4] = 1;
			std::memcpy(at, source, sizeof source);
			break;
		}
		std::memcpy(result, at, sizeof result);
		wrong += std::memcmp(result, source, sizeof source) != 0;
	}
	sigaction(SIGSEGV, &old, NULL);
	munmap(page, 3 * PAGE);
	std::printf("page faults: %d, %d wrong\n", faults, wrong);
}

static sigjmp_buf back;
static int code;

static void on_error(int number, siginfo_t *info, void *context)
{
	const ucontext_t *user = (const ucontext_t *)context;

	code = number * 100 + info->si_code * 10 + ((user->uc_mcontext.arm_cpsr >> 5) & 1);
	siglongjmp(back, 1);
}

static void errors(void)
{
	struct sigaction action = {};
	static double storage[3];
	int codes[4] = {};
	int *volatile nowhere = (int *)16;

	action.sa_sigaction = on_error;
	action.sa_flags = SA_SIGINFO | SA_NODEFER;
	for (int number : { SIGILL, SIGBUS, SIGSEGV, SIGTRAP }) {
		must(sigaction(number, &action, NULL) == 0, "sigaction");
	}
	for (volatile int i = 0; i < 4; i++) {
		if (sigsetjmp(back, 1) != 0) {
			codes[i] = code & ~1;
			continue;
		}
		if (i == 0) {
			__asm__ volatile("udf #0");
		}
		else if (i == 1) {
			uint32_t old;
			__asm__ volatile("ldrex %0, [%1]" : "=r"(old) : "r"((char *)storage + 2) : "memory");
		}
		else if (i == 2) {
			*nowhere = 1;
		}
		else {
			((void (*)(void))0x1000)();
		}
	}
	for (int number : { SIGILL, SIGBUS, SIGSEGV, SIGTRAP }) {
		signal(number, SIG_DFL);
	}
	std::printf("errors: %d %d %d %d\n", codes[0], codes[1], codes[2], codes[3]);
}

/* A32 and T32 functions that are written, called and written again */
static void new_code(void)
{
	uint8_t *area = (uint8_t *)mmap(NULL, PAGE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	int wrong = 0;

	must(area != MAP_FAILED, "mmap");
	for (int i = 0; i < 200 * rounds; i++) {
		uint32_t arm[] = { 0xE3000000U | ((i & 0xF000) << 4) | (i & 0xFFF), 0xE12FFF1EU };	/* MOVW r0, #i; BX lr */
		uint16_t thumb[] = { (uint16_t)(0x2000 | (i & 0xFF)), 0x4770 };	/* MOVS r0, #i; BX lr */

		if (i % 2) {
			std::memcpy(area, arm, sizeof arm);
		}
		else {
			std::memcpy(area, thumb, sizeof thumb);
		}
		__builtin___clear_cache((char *)area, (char *)area + 16);
		int value = ((int (*)(void))(area + (i % 2 ? 0 : 1)))();
		wrong += value != (i % 2 ? (i & 0xFFFF) : (i & 0xFF));
	}
	munmap(area, PAGE);
	std::printf("new code: %d wrong\n", wrong);
}

/* fork with changed pages, pipes, and exec of this program */
static void processes(const char *self)
{
	std::vector<uint32_t> data(20000, 7);
	int wrong = 0;

	for (int i = 0; i < 4 * rounds; i++) {
		int pipes[2];
		uint32_t answer = 0;
		int status;

		must(pipe(pipes) == 0, "pipe");
		pid_t child = fork();
		must(child >= 0, "fork");
		if (child == 0) {
			for (auto &value : data) {
				value += i;
			}
			for (auto value : data) {
				answer += value;
			}
			must(write(pipes[1], &answer, 4) == 4, "write");
			_exit(i);
		}
		must(read(pipes[0], &answer, 4) == 4, "read");
		must(waitpid(child, &status, 0) == child, "waitpid");
		close(pipes[0]);
		close(pipes[1]);
		wrong += (answer != 20000U * (7 + i)) || (WEXITSTATUS(status) != i % 256) || (data[19999] != 7);
	}
	pid_t child = fork();
	int status = 0;
	if (child == 0) {
		setenv("USER32", "from exec", 1);
		execl(self, self, "exec", (char *)NULL);
		_exit(99);
	}
	waitpid(child, &status, 0);
	std::printf("processes: %d wrong, exec gives %d\n", wrong, WEXITSTATUS(status));
}

static uint32_t deep(uint32_t n)
{
	volatile uint32_t room[64];

	room[n % 64] = n;
	return n == 0 ? 0 : deep(n - 1) + (room[n % 64] & 1);
}

static void library(void)
{
	std::map<std::string, int> words;
	int caught = 0;
	int64_t big = -1234567890123456789LL;
	char line[80];
	FILE *file = std::tmpfile();

	for (int i = 0; i < 50; i++) {
		try {
			if (i % 5 == 0) {
				throw std::out_of_range(std::to_string(i));
			}
			std::vector<int>(3).at(i);
		}
		catch (const std::out_of_range &e) {
			caught++;
			words[e.what()]++;
		}
	}
	must(file != NULL, "tmpfile");
	must(lseek64(fileno(file), 5LL << 30, SEEK_SET) == 5LL << 30, "lseek64");
	must(write(fileno(file), "end", 3) == 3, "write");
	off64_t size = lseek64(fileno(file), 0, SEEK_END);
	std::fclose(file);
	std::snprintf(line, sizeof line, "%lld %.17g %a", (long long)(big / 1000003), std::exp(1.25), std::cbrt(3.0));
	std::printf("library: %d caught, %u deep, %lld bytes, %s, %ld\n", caught - (int)words.size(), deep(8000), (long long)size, line,
		std::strtol("7fffffff", NULL, 16));
}

/* The page of functions that the kernel gives to old programs, and the clocks */
static void kernel_functions(void)
{
	typedef int (*CompareAndSwap)(int, int, volatile int *);
	int helpers = *(int *)0xFFFF0FFCU;
	volatile int word = 4;
	int failed = ((CompareAndSwap)0xFFFF0FC0U)(4, 9, &word);
	uint32_t tls;
	struct timespec a, b;
	int backward = 0;

	__asm__ volatile("mrc p15, 0, %0, c13, c0, 3" : "=r"(tls));
	int same = tls == ((uint32_t (*)(void))0xFFFF0FE0U)();
	clock_gettime(CLOCK_MONOTONIC, &a);
	for (int i = 0; i < 2000; i++) {
		clock_gettime(CLOCK_MONOTONIC, &b);
		backward += (b.tv_sec < a.tv_sec) || ((b.tv_sec == a.tv_sec) && (b.tv_nsec < a.tv_nsec));
		a = b;
	}
	std::printf("kernel functions: version %d, swap %d %d, thread %d, clock back %d\n", helpers, failed, word, same, backward);
}

int main(int argc, char **argv)
{
	if ((argc == 2) && (std::strcmp(argv[1], "exec") == 0)) {
		return std::strcmp(std::getenv("USER32"), "from exec") == 0 ? 42 : 1;
	}
	if (argc == 2) {
		rounds = std::atoi(argv[1]);
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	machine();
	atomics();
	pairs();
	thread_local_data();
	queue();
	calculations();
	page_faults();
	errors();
	new_code();
	processes(argv[0]);
	library();
	kernel_functions();
	return 0;
}
