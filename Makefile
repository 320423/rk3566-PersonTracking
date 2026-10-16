CXX = g++
CXXFLAGS = -O2 -std=c++11 -pthread -Iinclude -I/usr/include/opencv4
LDLIBS = -lopencv_dnn -lopencv_imgcodecs -lopencv_imgproc -lopencv_highgui -lopencv_videoio -lopencv_core -lrknnrt

detect_image: detect_image.cpp include/rknn_api.h
	$(CXX) $(CXXFLAGS) detect_image.cpp $(LDLIBS) -o detect_image

camera_view: camera_view.cpp
	$(CXX) $(CXXFLAGS) camera_view.cpp $(LDLIBS) -o camera_view

camera_detect: camera_detect.cpp include/rknn_api.h
	$(CXX) $(CXXFLAGS) camera_detect.cpp $(LDLIBS) -o camera_detect

tcp_receiver:
	python3 tcp_receiver.py
