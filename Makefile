all: my-branch-predictor

my-branch-predictor: branch_sim.cpp
	g++ -O3 -march=native -DNDEBUG -flto=auto -pipe -std=c++20 branch_sim.cpp -o my-branch-predictor

clean:
	rm -f my-branch-predictor
