Feature: Fault report

  @nffwmgt-rec-4:1 @disk
  Scenario: Each start gets a file with its faults, and one without a fault has a file too
    Given the test case
      """
      begin report_case 0.1
      var speed float 1000
      var fault int 0
      sch control 3
      mod - sch_decim fast control 1
      # Milliseconds since the start
      mod uptime int_f control @speed
      # Reports a fault when the variable changes
      mod broken test_fault control @fault
      mod - fault_report ext
      end report_case
      """
    And the device runs the test case
    And "uptime.out" is recorded in each run of "control"
    And 100 ms pass
    Then the file "/ext/fault/00001.txt" has a line with "load: complete"
    And the file "/ext/fault/00001.txt" has no line with "test.fault"
    When the variable "fault" is set to 1
    And 100 ms pass
    Then the file "/ext/fault/00001.txt" has a line with "test.fault broken x1"
    When the device restarts
    And "uptime.out" is recorded in each run of "control"
    And 100 ms pass
    Then the file "/ext/fault/00002.txt" has a line with "load: complete"
    And the file "/ext/fault/00002.txt" has no line with "test.fault"
    And the file "/ext/fault/00001.txt" has a line with "test.fault broken x1"
