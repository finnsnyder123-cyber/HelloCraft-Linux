package dev.hnmc.link;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;

/**
 * The few libc calls we need on Linux, bound through the Java Foreign Function API (no JNI), plus the names of
 * the shared objects the Hello Neighbor side uses. Mirrors {@link Win32} one to one:
 *
 * <ul>
 *   <li>{@code shm_open(name, O_RDWR | O_CREAT, 0600)} - the shared memory object ("Local\\Foo" becomes
 *       "/Local~Foo", because a POSIX name cannot hold a backslash). It lives in /dev/shm and goes away with the
 *       session. The Hello Neighbor side (protocol/hn_shm_linux.h) opens the same file as $XDG_RUNTIME_DIR/hellocraft/Local~Foo;
 *       both are the same directory when XDG_RUNTIME_DIR is /dev/shm (as on SteamOS) or unset - and when it is not,
 *       this side opens that path directly instead.</li>
 *   <li>{@code mmap}, {@code munmap}, {@code close}, {@code ftruncate}</li>
 *   <li>{@code clock_gettime(CLOCK_MONOTONIC)} - the same milliseconds {@code GetTickCount64} gives on Windows.</li>
 * </ul>
 */
final class Posix {
	private Posix() {}

	static final int O_RDWR = 0x2;
	static final int O_CREAT = 0x40;
	static final int O_CLOEXEC = 0x80000;
	static final int PROT_READ = 0x1;
	static final int PROT_WRITE = 0x2;
	static final int MAP_SHARED = 0x1;
	static final int CLOCK_MONOTONIC = 1;
	static final long MS_PER_SEC = 1000L, MS_PER_NSEC = 1_000_000L;

	private static final Linker LINKER = Linker.nativeLinker();
	private static final SymbolLookup LIBC = SymbolLookup.libraryLookup("libc.so.6", Arena.global());

	private static MethodHandle bind(String name, FunctionDescriptor fd) {
		return LINKER.downcallHandle(LIBC.find(name).orElseThrow(() -> new UnsatisfiedLinkError(name)), fd);
	}

	private static final MethodHandle SHM_OPEN = bind("shm_open",
		FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
	private static final MethodHandle OPEN = bind("open",
		FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
	private static final MethodHandle MMAP = bind("mmap",
		FunctionDescriptor.of(ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_LONG, ValueLayout.JAVA_INT,
			ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_LONG));
	private static final MethodHandle MUNMAP = bind("munmap", FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.JAVA_LONG));
	private static final MethodHandle CLOSE = bind("close", FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
	private static final MethodHandle FTRUNCATE = bind("ftruncate", FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_LONG));
	private static final MethodHandle CLOCK_GETTIME = bind("clock_gettime",
		FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.ADDRESS));

	/** Where the Hello Neighbor side keeps its shared objects: $XDG_RUNTIME_DIR/hellocraft, else /tmp/hellocraft. */
	static Path runtimeDir() {
		String base = System.getenv("XDG_RUNTIME_DIR");
		if (base == null || base.isEmpty()) base = "/tmp";
		return Path.of(base, "hellocraft");
	}

	/** "/Local~Foo" for the mapping name "Local\\Foo" - the POSIX shared-memory name. */
	static String shmName(String mappingName) {
		StringBuilder sb = new StringBuilder(mappingName.length() + 1);
		sb.append('/');
		for (int i = 0; i < mappingName.length(); i++) {
			char c = mappingName.charAt(i);
			sb.append(c == '\\' || c == '/' ? '~' : c);
		}
		return sb.toString();
	}

	record Created(int fd, boolean alreadyExisted) {}

	/**
	 * Opens (creating if needed) the shared object behind a mapping name, exactly where the native side looks for
	 * it: /dev/shm when that is where the runtime folder is, else $XDG_RUNTIME_DIR/hellocraft, else /tmp/hellocraft.
	 */
	static Created openShared(String mappingName) {
		Path dir = runtimeDir();
		String fileName = shmName(mappingName).substring(1);
		if (dir.toString().equals("/dev/shm")) {
			// The kernel's own shm area: use shm_open, so the object has the usual /dev/shm/<name> form.
			Path direct = dir.resolve(fileName);
			if (!Files.exists(direct)) {
				try (Arena arena = Arena.ofConfined()) {
					int fd = (int) SHM_OPEN.invoke(arena.allocateFrom(shmName(mappingName)), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
					if (fd >= 0) return new Created(fd, !Files.exists(direct));
				} catch (Throwable ignored) {
					// fall through to the direct path below
				}
			}
		}
		try {
			Files.createDirectories(dir);
		} catch (Exception e) {
			throw new IllegalStateException("Cannot create " + dir, e);
		}
		Path file = dir.resolve(fileName);
		boolean existed = Files.exists(file);
		try (Arena arena = Arena.ofConfined()) {
			int fd = (int) OPEN.invoke(arena.allocateFrom(file.toString()), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
			if (fd < 0) throw new IllegalStateException("open(" + file + ") failed, errno " + errno());
			return new Created(fd, existed);
		} catch (RuntimeException e) {
			throw e;
		} catch (Throwable t) {
			throw new IllegalStateException(t);
		}
	}

	static void truncate(int fd, long bytes) {
		try {
			int ignored = (int) FTRUNCATE.invoke(fd, bytes);
		} catch (Throwable t) {
			throw new IllegalStateException(t);
		}
	}

	static MemorySegment map(int fd, long bytes) {
		try {
			MemorySegment p = (MemorySegment) MMAP.invoke(MemorySegment.NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0L);
			if (p.address() == -1L) throw new IllegalStateException("mmap failed, errno " + errno());
			return p.reinterpret(bytes);
		} catch (RuntimeException e) {
			throw e;
		} catch (Throwable t) {
			throw new IllegalStateException(t);
		}
	}

	static void unmap(MemorySegment view) {
		try {
			int ignored = (int) MUNMAP.invoke(view, view.byteSize());
		} catch (Throwable ignored) {
			// best effort on shutdown
		}
	}

	static void closeFd(int fd) {
		try {
			int ignored = (int) CLOSE.invoke(fd);
		} catch (Throwable ignored) {
			// best effort on shutdown
		}
	}

	/** Milliseconds since an arbitrary point (boot): only differences matter, like GetTickCount64. */
	static long monotonicMs() {
		try (Arena arena = Arena.ofConfined()) {
			MemorySegment ts = arena.allocate(16); // struct timespec { time_t tv_sec; long tv_nsec; }
			int rc = (int) CLOCK_GETTIME.invoke(CLOCK_MONOTONIC, ts);
			if (rc != 0) return System.nanoTime() / MS_PER_NSEC;
			long sec = ts.get(ValueLayout.JAVA_LONG, 0);
			long nsec = ts.get(ValueLayout.JAVA_LONG, 8);
			return sec * MS_PER_SEC + nsec / MS_PER_NSEC;
		} catch (Throwable t) {
			return System.nanoTime() / MS_PER_NSEC;
		}
	}

	private static String errno() {
		return "see the message above (Java's foreign API does not expose errno to this code)";
	}
}
