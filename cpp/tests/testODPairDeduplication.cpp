#include "helpers.h"
#include "sample_graphs.h"

#include <hipop/create.h>
#include <hipop/graph.h>
#include <hipop/graph_path.h>
#include <hipop/shortest_path.h>

#include <cmath>
#include <iostream>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

using namespace hipop;


/**
 * Base case: some origin-destination pairs are identical, some are distinct,
 * and all auxiliary parameters are the same.
 */
static void testBaseCase() {
    std::cout << "TEST CASE Base case" << std::endl;

    OrientedGraph G = simple_graph(false);
    std::unordered_map<std::string, std::string> labelToCostFamily = {{"CarLayer", "CAR"}};

    auto paths = parallelDijkstra(
        G,
        {"A", "B", "A", "A", "A", "B", "B"},
        {"E", "F", "E", "E", "I", "F", "C"},
        std::vector<std::unordered_map<std::string, std::string>>(7, labelToCostFamily),
        "time",
        2
    );

    const PathCost expectedAE = {makePath(G, {"A_D", "D_E"}), 8};
    const PathCost expectedBF = {makePath(G, {"B_C", "C_F"}), 5.5};
    const PathCost expectedBC = {makePath(G, {"B_C"}), 1.5};

    assertTrue(paths.size() == 7, "Expected exactly 7 results");
    assertEqualPaths(paths[0], expectedAE, "Wrong path #0 (A -> E)");
    assertEqualPaths(paths[1], expectedBF, "Wrong path #1 (B -> F)");
    assertEqualPaths(paths[2], expectedAE, "Wrong path #2 (A -> E)");
    assertEqualPaths(paths[3], expectedAE, "Wrong path #3 (A -> E)");
    assertEqualPaths(paths[4], std::nullopt, "Wrong path #4 (A -> I)");
    assertEqualPaths(paths[5], expectedBF, "Wrong path #5 (B -> F)");
    assertEqualPaths(paths[6], expectedBC, "Wrong path #6 (B -> C)");
}


/**
 * Origin-destination pairs that differ from each other only by their respective `labelToCostFamily`
 * must not be considered as identical.
 */
static void testDistinctLabelToCostFamily() {
    std::cout << "TEST CASE Distinct label to cost family" << std::endl;

    // The shortest path from A to C is through B for cars, and direct for trucks.
    //
    //         1 / 5
    //    A --------> B
    //     \          |
    //      \         | 1 / 5       Costs are given as: car / truck
    //       \        v
    //        ------> C
    //         4 / 4
    //
    OrientedGraph G;
    G.AddNode("A", 0, 0);
    G.AddNode("B", 1, 0);
    G.AddNode("C", 1, 1);
    G.AddLink("A_B", "A", "B", 1, {{"CAR", {{"time", 1}}}, {"TRUCK", {{"time", 5}}}}, "RoadLayer");
    G.AddLink("B_C", "B", "C", 1, {{"CAR", {{"time", 1}}}, {"TRUCK", {{"time", 5}}}}, "RoadLayer");
    G.AddLink("A_C", "A", "C", 1, {{"CAR", {{"time", 4}}}, {"TRUCK", {{"time", 4}}}}, "RoadLayer");

    std::unordered_map<std::string, std::string> car = {{"RoadLayer", "CAR"}};
    std::unordered_map<std::string, std::string> truck = {{"RoadLayer", "TRUCK"}};

    auto paths = parallelDijkstra(
        G,
        {"A", "A"},
        {"C", "C"},
        {car, truck},
        "time",
        2
    );

    assertTrue(paths.size() == 2, "Expected exactly 2 results");
    assertEqualPaths(paths[0], PathCost{makePath(G, {"A_B", "B_C"}), 2}, "Wrong path for car");
    assertEqualPaths(paths[1], PathCost{makePath(G, {"A_C"}), 4}, "Wrong path for truck");
}


/**
 * Origin-destination pairs that differ from each other only by their respective cost metrics
 * must not be considered as identical.
 */
static void testDistinctCostMetrics() {
    std::cout << "TEST CASE Distinct cost metrics" << std::endl;

    OrientedGraph G = graph_with_special_cost_values();
    std::unordered_map<std::string, std::string> labelToCostFamily = {{"CarLayer", "CAR"}};

    auto paths = parallelDijkstraHeterogeneousCosts(
        G,
        {"A", "A"},
        {"C", "C"},
        {labelToCostFamily, labelToCostFamily},
        {"time", "generalized_cost"},
        2
    );

    assertTrue(paths.size() == 2, "Expected exactly 2 results");
    assertEqualPaths(paths[0], PathCost{makePath(G, {"A_B", "B_C"}), 1}, "Wrong path for time");
    assertEqualPaths(paths[1], PathCost{makePath(G, {"A_C"}), 2.5}, "Wrong path for generalized cost");
}


/**
 * Origin-destination pairs that differ from each other only by their respective `accessibleLinkLabels`
 * must not be considered as identical.
 */
static void testDistinctAccessibleLinkLabels() {
    std::cout << "TEST CASE Distinct accessible link labels" << std::endl;

    OrientedGraph G = simple_graph(true);
    std::unordered_map<std::string, std::string> labelToCostFamily = {{"CarLayer", "CAR"}, {"BusLayer", "BUS"}};
    setstring carOnly = {"CarLayer"};
    setstring carAndBus = {"CarLayer", "BusLayer"};

    auto paths = parallelDijkstra(
        G,
        {"A", "A"},
        {"E", "E"},
        {labelToCostFamily, labelToCostFamily},
        "time",
        2,
        {carOnly, carAndBus}
    );

    assertTrue(paths.size() == 2, "Expected exactly 2 results");
    assertEqualPaths(paths[0], PathCost{makePath(G, {"A_D", "D_E"}), 8}, "Wrong path for car-only");
    assertEqualPaths(paths[1], PathCost{makePath(G, {"A_E"}), 7}, "Wrong path for car+bus");
}


/**
 * With `parallelKShortestPath(..)`, origin-destination pairs that differ from each other only by their respective
 * `kPaths` must get the same paths as if `KShortestPath(..)` was called separately for each of them.
 */
static void testDistinctKPaths() {
    std::cout << "TEST CASE Distinct kPaths" << std::endl;

    //         1           1
    //    A --------> B --------> C
    //    |           |           |
    //   5|           |5          |1
    //    |           |           |
    //    v           v           v
    //    D --------> E --------> F
    //         5           1
    //
    // There are 3 possible paths from A to F:
    //  - (P1) ABCF with cost 3,
    //  - (P2) ABEF with cost 7,
    //  - (P3) ADEF with cost 11.
    // KShortestPath(..) does not necessarily find them in order of increasing costs:
    // with a cost multiplier of 10, (P3) is found before (P2).
    OrientedGraph G;
    G.AddNode("A", 0, 0);
    G.AddNode("B", 1, 0);
    G.AddNode("C", 2, 0);
    G.AddNode("D", 0, 1);
    G.AddNode("E", 1, 1);
    G.AddNode("F", 2, 1);
    G.AddLink("A_B", "A", "B", 1, {{"CAR", {{"time", 1}}}}, "CarLayer");
    G.AddLink("B_C", "B", "C", 1, {{"CAR", {{"time", 1}}}}, "CarLayer");
    G.AddLink("D_E", "D", "E", 1, {{"CAR", {{"time", 5}}}}, "CarLayer");
    G.AddLink("E_F", "E", "F", 1, {{"CAR", {{"time", 1}}}}, "CarLayer");
    G.AddLink("A_D", "A", "D", 1, {{"CAR", {{"time", 5}}}}, "CarLayer");
    G.AddLink("B_E", "B", "E", 1, {{"CAR", {{"time", 5}}}}, "CarLayer");
    G.AddLink("C_F", "C", "F", 1, {{"CAR", {{"time", 1}}}}, "CarLayer");

    std::unordered_map<std::string, std::string> labelToCostFamily = {{"CarLayer", "CAR"}};

    auto expectedK2 = KShortestPath(G, "A", "F", "time", {}, labelToCostFamily, INFINITY, INFINITY, 10, 1, 2, false);
    assertTrue(expectedK2.size() == 2, "Expected exactly 2 paths with KShortestPath for K=2");
    assertEqualPaths(expectedK2[0], PathCost{makePath(G, {"A_B", "B_C", "C_F"}), 3}, "Wrong path #0 for K=2");
    assertEqualPaths(expectedK2[1], PathCost{makePath(G, {"A_D", "D_E", "E_F"}), 11}, "Wrong path #1 for K=2");

    auto expectedK3 = KShortestPath(G, "A", "F", "time", {}, labelToCostFamily, INFINITY, INFINITY, 10, 1, 3, false);
    assertTrue(expectedK3.size() == 3, "Expected exactly 3 paths with KShortestPath for K=3");
    assertEqualPaths(expectedK3[0], PathCost{makePath(G, {"A_B", "B_C", "C_F"}), 3}, "Wrong path #0 for K=3");
    assertEqualPaths(expectedK3[1], PathCost{makePath(G, {"A_D", "D_E", "E_F"}), 11}, "Wrong path #1 for K=3");
    assertEqualPaths(expectedK3[2], PathCost{makePath(G, {"A_B", "B_E", "E_F"}), 7}, "Wrong path #2 for K=3");

    // Same origin-destination pairs in a single batch.
    auto paths = parallelKShortestPath(
        G,
        {"A", "A"},
        {"F", "F"},
        "time",
        {labelToCostFamily, labelToCostFamily},
        {},
        INFINITY,
        INFINITY,
        10,
        1,
        {2, 3}, // Identical OD pairs, except here (`kPaths` parameter).
        2
    );

    assertTrue(paths.size() == 2, "Expected exactly 2 results");

    assertTrue(paths[0].size() == 2, "Expected exactly 2 paths for K=2 in batch");
    assertEqualPaths(paths[0][0], expectedK2[0], "Wrong path #0 for K=2 in batch");
    assertEqualPaths(paths[0][1], expectedK2[1], "Wrong path #1 for K=2 in batch");

    assertTrue(paths[1].size() == 3, "Expected exactly 3 paths for K=3 in batch");
    assertEqualPaths(paths[1][0], expectedK3[0], "Wrong path #0 for K=3 in batch");
    assertEqualPaths(paths[1][1], expectedK3[1], "Wrong path #1 for K=3 in batch");
    assertEqualPaths(paths[1][2], expectedK3[2], "Wrong path #2 for K=3 in batch");
}


/**
 * Distinct origin-destination pairs must not be considered as identical
 * if the concatenation of their node IDs happens to be the same.
 *
 * Remark: origin/destination deduplication used to rely on string concatenation
 * to build a unique key for each origin-destination pair. Don't do that!
 * This test case ensures that this approach is not used anymore.
 */
static void testAmbiguousNodeIdConcatenation() {
    std::cout << "TEST CASE Ambiguous node ID concatenation" << std::endl;

    OrientedGraph G = makeManhattan(12, 1);
    std::unordered_map<std::string, std::string> labelToCostFamily = {{"", "PersonalCar"}};

    auto paths = parallelDijkstra(
        G,
        {"1", "12"},
        {"23", "3"}, // "1" + "23" == "12" + "3"
        {labelToCostFamily, labelToCostFamily},
        "length",
        2
    );

    // Just check that the paths are feasible and correspond to the expected origin-destination pairs,
    // to ensure that no node ID collision (due to string concatenation) has occurred during the deduplication process.
    assertTrue(paths.size() == 2, "Expected exactly 2 results");
    assertTrue(paths[0].has_value() && paths[1].has_value(), "Expected feasible paths");
    const OrientedGraphPath &path0 = paths[0]->first;
    const OrientedGraphPath &path1 = paths[1]->first;
    assertTrue(path0.origin()->id() == "1" && path0.destination()->id() == "23", "Wrong path for 1 -> 23");
    assertTrue(path1.origin()->id() == "12" && path1.destination()->id() == "3", "Wrong path for 12 -> 3");
}


int testODPairDeduplication(int, char**) {
    testBaseCase();
    testDistinctLabelToCostFamily();
    testDistinctCostMetrics();
    testDistinctAccessibleLinkLabels();
    testDistinctKPaths();
    testAmbiguousNodeIdConcatenation();
    std::cout << "DONE" << std::endl;
    return 0;
}
