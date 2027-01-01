Feature: Host access

  @nffw-host-2:1
  Scenario: A parameter that a host changes takes effect without a restart
    Given the test case
      """
      begin parameter_case 0.1
      var gain float 2
      var speed float 1000
      sch control 3
      mod - sch_decim fast control 1
      # Milliseconds since the start
      mod uptime int_f control @speed
      mod output mul_f control uptime.out @gain
      end parameter_case
      """
    And the device runs the test case
    And "uptime.out" and "output.out" are recorded in each run of "control"
    And 100 ms pass
    Then "uptime.out" is 100
    And "output.out" is 200
    When the variable "gain" is set to 3
    And 1 ms pass
    Then "uptime.out" is 101
    And "output.out" is 303
