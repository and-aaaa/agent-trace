# Monitor build (FEAT-002): the dashboard SPA is built with dx, then embedded
# into the agent-trace binary. Output: build/monitor/agent-trace.
ROOT := $(abspath ../..)
TARGET_DIR := $(ROOT)/build/monitor/target
DIST := $(TARGET_DIR)/dx/dashboard/release/web/public
CARGO_ENV := CARGO_TARGET_DIR=$(TARGET_DIR)

.PHONY: all dashboard cli test fmt fmt-check lint clean

all: cli

dashboard:
	cd dashboard && $(CARGO_ENV) dx build --platform web --release

cli: dashboard
	$(CARGO_ENV) AGENT_TRACE_DASHBOARD_DIST=$(DIST) cargo build --release -p cli
	install -m 0755 $(TARGET_DIR)/release/agent-trace $(ROOT)/build/monitor/agent-trace

test:
	$(CARGO_ENV) cargo test --workspace

fmt:
	cargo fmt --all

fmt-check:
	cargo fmt --all --check

lint:
	$(CARGO_ENV) cargo clippy --workspace --all-targets -- -D warnings

clean:
	rm -rf $(ROOT)/build/monitor
