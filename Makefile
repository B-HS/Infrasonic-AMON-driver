SHELL := /bin/bash
CXX := clang++
CXXFLAGS := -std=c++17 -O2 -fPIC -Wall -Wextra -Wno-deprecated-declarations -Isrc
FRAMEWORKS := -framework CoreAudio -framework CoreFoundation -framework IOKit
TARGET := build/AmonHAL.driver
BINARY := $(TARGET)/Contents/MacOS/AmonHAL

SOURCES := src/hal/AmonHAL.cpp src/usb/amon_usb.cpp src/control/amon_control.cpp src/midi/amon_midi.cpp

.PHONY: all clean install-user install-system panel

all: $(BINARY)

panel:
	cd panel && xcodegen generate
	cd panel && xcodebuild -project AmonPanel.xcodeproj -scheme AmonPanel -configuration Release \
		-derivedDataPath ../build/panel-derived SYMROOT=../build/panel build

$(BINARY): $(SOURCES) src/usb/amon_usb.h src/control/amon_control.h src/hal/Info.plist
	@mkdir -p $(TARGET)/Contents/MacOS
	$(CXX) $(CXXFLAGS) -bundle $(SOURCES) $(FRAMEWORKS) -o $(BINARY)
	@cp src/hal/Info.plist $(TARGET)/Contents/Info.plist
	@codesign --force --sign - $(TARGET) 2>/dev/null || true

clean:
	rm -rf build

install-user: all
	@mkdir -p ~/Library/Audio/Plug-Ins/HAL
	@rm -rf ~/Library/Audio/Plug-Ins/HAL/AmonHAL.driver
	@cp -R $(TARGET) ~/Library/Audio/Plug-Ins/HAL/
	@echo "installed to ~/Library/Audio/Plug-Ins/HAL/AmonHAL.driver"

install-system: all
	@sudo rm -rf /Library/Audio/Plug-Ins/HAL/AmonHAL.driver
	@sudo cp -R $(TARGET) /Library/Audio/Plug-Ins/HAL/
	@echo "installed to /Library/Audio/Plug-Ins/HAL/AmonHAL.driver"
