Feature: Filters

  @nffwfun-calc-6:1 @board
  Scenario: A filter continues from its last value after an input that is not a number
    Given the test case
      """
      begin lowpass_case 0.1
      var value float 1
      var divisor float 1
      sch filtering 3
      mod - sch_decim fast filtering 1
      # 1, or NaN while the divisor is 0
      mod ratio div_f filtering @divisor @divisor
      mod input mul_f filtering @value ratio.out
      # 0.1 Hz in rad/s
      mod filter lowpass_f filtering input.out 0.6283
      end lowpass_case
      """
    And the device runs the test case
    And "input.out" and "filter.out" are recorded in each run of "filtering"
    And 100 ms pass
    And the variable "divisor" is set to 0
    And the variable "value" is set to 2
    And 500 ms pass
    Then "input.out" is not a number
    And "filter.out" is 1.0
    When the variable "divisor" is set to 1
    And 1000 ms pass
    Then "input.out" is 2.0
    And "filter.out" is between 1.44 and 1.49
