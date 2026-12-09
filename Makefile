# Top-level build entry point (REQ-BUILD-1): `make` builds, `make test` runs
# every unprivileged test. Each module has its own Makefile.

.PHONY: all daemon monitor test test-daemon test-monitor build-tests \
	test-privileged fmt-daemon fmt-check-daemon lint-daemon lint-monitor clean

all: daemon monitor

daemon:
	$(MAKE) --no-print-directory -C src/daemon

monitor:
	$(MAKE) --no-print-directory -C src/monitor

test: test-daemon test-monitor

test-monitor:
	$(MAKE) --no-print-directory -C src/monitor test

lint-monitor:
	$(MAKE) --no-print-directory -C src/monitor lint

test-daemon:
	$(MAKE) --no-print-directory -C src/daemon test

build-tests:
	$(MAKE) --no-print-directory -C src/daemon build-tests

# Run with sudo after `make build-tests`; builds nothing.
test-privileged:
	$(MAKE) --no-print-directory -C src/daemon test-privileged

fmt-daemon:
	$(MAKE) --no-print-directory -C src/daemon fmt

fmt-check-daemon:
	$(MAKE) --no-print-directory -C src/daemon fmt-check

lint-daemon:
	$(MAKE) --no-print-directory -C src/daemon lint

clean:
	$(MAKE) --no-print-directory -C src/daemon clean
	rm -rf build
