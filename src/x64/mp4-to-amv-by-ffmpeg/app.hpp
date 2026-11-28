// app.h
#pragma once
#include <string>
struct App {
    const std::string version = "0.0.3";
    const std::string name = "mp4-to-amv";
    const std::string author = "Zavian";
    const int  build = 20261128;
};

inline const App app;