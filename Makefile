CXX = g++
CXXFLAGS = -O2 -std=c++11 -pthread -Iinclude -I/usr/include/opencv4
LDLIBS = -lopencv_dnn -lopencv_imgcodecs -lopencv_imgproc -lopencv_highgui -lopencv_videoio -lopencv_core -lrknnrt

camera_detect: src/main.cpp src/latest_frame_camera.cpp src/rknn_detector.cpp src/receiver_client.cpp include/detection.h include/latest_frame_camera.h include/rknn_detector.h include/receiver_client.h include/rknn_api.h
	$(CXX) $(CXXFLAGS) src/main.cpp src/latest_frame_camera.cpp src/rknn_detector.cpp src/receiver_client.cpp $(LDLIBS) -o camera_detect

tcp_receiver:
	python3 tcp_receiver.py
