# Top-level build entry point (REQ-BUILD-1): `make` builds, `make test` runs
# every unprivileged test. Each module has its own Makefile.

.PHONY: all daemon monitor test test-daemon test-monitor build-tests \
	test-privileged fmt-daemon fmt-check-daemon lint-daemon lint-monitor clean

all: daemon monitor

daemon:
	$(MAKE) --no-print-directory -C daemon

monitor:
	$(MAKE) --no-print-directory -C monitor

test: test-daemon test-monitor

test-monitor:
	$(MAKE) --no-print-directory -C monitor test

lint-monitor:
	$(MAKE) --no-print-directory -C monitor lint

test-daemon:
	$(MAKE) --no-print-directory -C daemon test

build-tests:
	$(MAKE) --no-print-directory -C daemon build-tests

# Run with sudo after `make build-tests`; builds nothing.
test-privileged:
	$(MAKE) --no-print-directory -C daemon test-privileged

fmt-daemon:
	$(MAKE) --no-print-directory -C daemon fmt

fmt-check-daemon:
	$(MAKE) --no-print-directory -C daemon fmt-check

lint-daemon:
	$(MAKE) --no-print-directory -C daemon lint

clean:
	$(MAKE) --no-print-directory -C daemon clean
	rm -rf build
