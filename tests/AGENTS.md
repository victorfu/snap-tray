# Test maintenance

- Search for the behavior and its failure modes before adding a case. Extend the closest suite unless the fixture, platform or dependencies require isolation.
- Put Qt Test suites in `tests/<Component>/tst_<Name>.cpp`. Use `QCOMPARE` and `QVERIFY` for observable outcomes. Prefer named `_data()` rows when only inputs and expected results vary.
- Mock external boundaries as needed. Assert call order only when it is part of the contract.
- When coverage overlaps, compare fixtures, data rows, platform guards and assertions. Keep distinct regression, boundary, concurrency and lifecycle checks.
- Consolidate equivalent cases only after confirming the surviving case catches the same failure. Similar code or line coverage alone is insufficient.
- When moving or removing tests, check [CTest registrations](CMakeLists.txt), named invocations and [affected modules](../scripts/affected-tests.cmake). Follow [project verification](../AGENTS.md#verification).
