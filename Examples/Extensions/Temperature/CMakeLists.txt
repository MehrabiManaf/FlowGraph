# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.21)
project(Temperature LANGUAGES CXX)
find_package(FlowGraph REQUIRED COMPONENTS ExtensionSDK)

flowgraph_add_plugin(Temperature Temperature.cpp)
flowgraph_package_extension(TemperaturePackage
    RUNTIME Temperature MANIFEST extension.json.in
    FILES examples/Convert.flow)
