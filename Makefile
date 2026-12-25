.SECONDARY:
all: app liba.so
app: main.o
	$(CXX) -rdynamic main.o -o app -pthread -ldl
lib%.so: %.o
	$(CXX) -shared $< -o $@
%.o: %.cpp
	$(CXX) -std=c++11 -I$(HRCPP) $(CXXFLAGS) -c $< -o $@
