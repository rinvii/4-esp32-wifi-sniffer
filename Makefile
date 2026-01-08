# Configuration
USER = administrator
HOST = remote-builder.local
DIR  = ~/pio
ENV  ?= esp32-c6-devkitc-1

# Colors
GREEN  := $(shell tput -Txterm setaf 2)
YELLOW := $(shell tput -Txterm setaf 3)
BLUE   := $(shell tput -Txterm setaf 4)
CYAN   := $(shell tput -Txterm setaf 6)
RESET  := $(shell tput -Txterm sgr0)

# Commands

# Build, flash and monitor
all: flash monitor

# Sync code to server
push:
	@echo "${BLUE} [Sync] Pushing code to server...${RESET}"
	@rsync -azh --delete \
		--exclude '.pio' \
		--exclude '.git' \
		--exclude '.venv' \
		--exclude '.vscode' \
		--exclude '__pycache__' \
		--exclude '.DS_Store' \
		./ $(USER)@$(HOST):$(DIR)/

# Compile on remote server
build: push
	@echo "${YELLOW} [Build] Compiling version: $(GIT_VERSION)...${RESET}"
	@ssh $(USER)@$(HOST) "cd $(DIR) && .venv/bin/pio run -e $(ENV)"

# Pull binaries from server
pull: build
	@echo "${BLUE} [Sync] Pulling binaries...${RESET}"
	@mkdir -p .pio/build/$(ENV)
	@rsync -azh $(USER)@$(HOST):$(DIR)/.pio/build/$(ENV)/*.bin .pio/build/$(ENV)/
	@rsync -azh $(USER)@$(HOST):$(DIR)/.pio/build/$(ENV)/*.elf .pio/build/$(ENV)/

# Flash firmware locally
flash: pull
	@echo "${GREEN} [Flash] Burning firmware...${RESET}"
	@esptool \
		--chip esp32c6 \
		--before default-reset --after hard-reset \
		write-flash -z --flash-mode dio --flash-size 8MB --flash-freq 80m \
		0x0 .pio/build/$(ENV)/bootloader.bin \
		0x8000 .pio/build/$(ENV)/partitions.bin \
		0x10000 .pio/build/$(ENV)/firmware.bin \

# Open serial monitor
monitor:
	@echo "${CYAN} [Monitor] Starting Serial Monitor...${RESET}"
	@pio device monitor

# Open remote menuconfig
menuconfig: push
	@echo "${YELLOW} [Config] Opening Menuconfig...${RESET}"
	@ssh -t $(USER)@$(HOST) "cd $(DIR) && .venv/bin/pio run -e $(ENV) -t menuconfig"

lint: push
	@echo "${YELLOW} [Check] Running Static Analysis on remote...${RESET}"
	@ssh $(USER)@$(HOST) "cd $(DIR) && .venv/bin/pio check -e $(ENV) --fail-on-defect=high --skip-packages"

# Generate IntelliSense config
init:
	@echo "${YELLOW} [Init] Generating Clangd map...${RESET}"
	@pio run -t compiledb

# Clean build artifacts
clean:
	@echo "${YELLOW} [Clean] Wiping remote build files...${RESET}"
	@ssh $(USER)@$(HOST) "cd $(DIR) && .venv/bin/pio run -e $(ENV) -t clean"
	@echo "${YELLOW} [Clean] Removing local binaries...${RESET}"
	@rm -rf .pio/build/$(ENV)
	@echo "${GREEN} [Clean] All clear.${RESET}"

gitingest:
	uvx gitingest . -e "compile_commands.json" -e "sdkconfig*" -e ".vscode/*" -e ".pio/*" -e ".cache/*" -e ".venv/*" -e "uv.lock"

help:
	@echo "  ${GREEN}make all${RESET}        : Sync, Build, Flash, and Monitor (One-click)"
	@echo "  ${GREEN}make build${RESET}      : Compile only (Remote)"
	@echo "  ${GREEN}make lint${RESET}      : Run Static Analysis (Remote)"
	@echo "  ${GREEN}make flash${RESET}      : Flash only (Local)"
	@echo "  ${GREEN}make monitor${RESET}    : Open Serial Monitor"
	@echo "  ${GREEN}make clean${RESET}      : Clean build files"
	@echo "  ${YELLOW}Target Environment:${RESET} $(ENV)"
