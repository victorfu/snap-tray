# Test maintenance

- Search for the behavior and its failure modes before adding a case. Extend the closest suite unless the fixture, platform or dependencies require isolation.
- Put Qt Test suites in `tests/<Component>/tst_<Name>.cpp`. Use `QCOMPARE` and `QVERIFY` for observable outcomes. Prefer named `_data()` rows when only inputs and expected results vary.
- Test asynchronous behavior through signals, state changes or explicit synchronization. Use bounded waits to catch hangs. Keep negative observation windows and simulated delays when they exercise a specific behavior, and explain what they prove.
- Keep machine-speed benchmarks separate from functional CI. Assert timing only when it is part of the behavior under test, such as a media timestamp gap, retry deadline or cancellation guarantee. Avoid using a fixed sleep to decide when work has completed.
- Use CTest timeouts as deadlock guards. If cumulative work exhausts a guard, measure the cases and isolate independent workloads. Keep all cases, data rows, assertions, platform guards and required test environments. Verify the registrations and rerun each group.
- To check queue latency and Media Foundation reload/close performance budgets on a reference machine, set `SNAPTRAY_TEST_MEDIA_PERFORMANCE=1` for `Encoding_EncodingWorker` and `Video_MediaFoundationPipeline`. The default stress test still runs every cycle and verifies reader destruction.
- Mock external boundaries as needed. Assert call order only when it is part of the contract.
- When coverage overlaps, compare fixtures, data rows, platform guards and assertions. Keep distinct regression, boundary, concurrency and lifecycle checks.
- Consolidate equivalent cases only after confirming the surviving case catches the same failure. Similar code or line coverage alone is insufficient.
- When moving or removing tests, check [CTest registrations](CMakeLists.txt), named invocations and [affected modules](../scripts/affected-tests.cmake). Follow [project verification](../AGENTS.md#verification).
