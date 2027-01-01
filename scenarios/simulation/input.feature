Feature: Inputs of a simulation

  @nffwsim-io-1:1
  Scenario: An input gives 0 or false before its first value, and then holds the last one
    Given the test case
      """
      begin input_case 0.1
      sch reading 3
      mod - sch_decim fast reading 1
      mod speed sim_in_f reading speed
      mod enable sim_in_b reading enable
      end input_case
      """
    And the device runs the test case
    And "speed.out" and "enable.out" are recorded in each run of "reading"
    And 100 ms pass
    Then "speed.out" is 0.0
    And "enable.out" is false
    When the input "speed" is set to 3
    And the input "enable" is set to true
    And 1 ms pass
    Then "speed.out" is 3.0
    And "enable.out" is true
    When 1000 ms pass
    Then "speed.out" is 3.0
    And "enable.out" is true
