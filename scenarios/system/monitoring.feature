Feature: Monitoring

  @nffw-mon-1:1 @fixture @board
  Scenario: A monitor reports that another schedule has stopped
    Given the test case
      """
      begin monitor_case 0.1
      var running bool true
      sch control 3
      sch watch 2
      mod - test_schedule fast control @running
      mod - sch_decim slow watch 1
      mod beat heartbeat_source control
      mod control_ok heartbeat_monitor watch beat.out 0.05
      end monitor_case
      """
    And the device runs the test case
    And "control_ok.healthy" is recorded in each run of "watch"
    And 100 ms pass
    Then "control_ok.healthy" is true
    When the variable "running" is set to false
    And 100 ms pass
    Then "control_ok.healthy" is false

  @nffw-mon-5:1 @fixture @board
  Scenario: A fault is reported in the log with its place and its number of times
    Given the test case
      """
      begin fault_case 0.1
      var speed float 1
      var faults int 0
      sch counting 3
      mod - sch_decim fast counting 1
      mod count int_f counting @speed
      mod broken test_fault counting @faults
      end fault_case
      """
    And the device runs the test case
    And "count.out" is recorded in each run of "counting"
    And 100 ms pass
    Then the log has no line with "[fault]: test.fault broken"
    When the variable "faults" is set to 1
    And 100 ms pass
    Then the log has the line "[fault]: test.fault broken x1"
    And "count.out" changed in each run
