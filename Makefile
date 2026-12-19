CXX = g++
QT_MODULES = Qt5Widgets Qt5DBus
CXXFLAGS = -O2 -std=c++11 -pthread -fPIC -Iinclude -I/usr/include/opencv4 $(shell pkg-config --cflags $(QT_MODULES))
LDLIBS = -lopencv_dnn -lopencv_imgcodecs -lopencv_imgproc -lopencv_videoio -lopencv_core -lrknnrt $(shell pkg-config --libs $(QT_MODULES))

SOURCES = src/main.cpp src/dashboard.cpp src/latest_frame_camera.cpp src/rknn_detector.cpp src/person_tracker.cpp src/intrusion_alarm.cpp src/receiver_client.cpp
OBJECTS = $(SOURCES:src/%.cpp=build/%.o)

.DELETE_ON_ERROR:
.PHONY: tcp_receiver test-dashboard check-syntax

main: $(OBJECTS) Makefile
	@$(CXX) $(CXXFLAGS) $(OBJECTS) $(LDLIBS) -o $@
	@printf 'BUILD_DONE %s\n' '$@'

build/%.o: src/%.cpp Makefile | build
	@$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@
	@printf 'BUILD_DONE %s\n' '$@'

build:
	@mkdir -p $@

tcp_receiver:
	python3 web/tcp_receiver.py

test-dashboard:
	$(CXX) $(CXXFLAGS) tests/test_dashboard.cpp src/dashboard.cpp $(shell pkg-config --libs $(QT_MODULES)) -o /tmp/wevst-test-dashboard
	dbus-run-session -- env QT_QPA_PLATFORM=offscreen /tmp/wevst-test-dashboard

check-syntax:
	$(CXX) $(CXXFLAGS) -fsyntax-only $(SOURCES)

-include $(OBJECTS:.o=.d)
