Feature: Derivative

  @nffwfun-calc-6:1
  Scenario: The derivative continues from its last state after an input that is not a number
    Given the test case
      """
      begin derivative_case 0.1
      var value float 1
      var divisor float 1
      sch deriving 3
      mod - sch_decim fast deriving 1
      # 1, or NaN while the divisor is 0
      mod ratio div_f deriving @divisor @divisor
      mod input mul_f deriving @value ratio.out
      # 20 Hz in rad/s
      mod derivative der_f deriving input.out 125.7
      # Adds up to the change of the input, also of one while it was not a number
      mod change int_f deriving derivative.out
      end derivative_case
      """
    And the device runs the test case
    And "input.out" and "change.out" are recorded in each run of "deriving"
    And 100 ms pass
    And the variable "divisor" is set to 0
    And the variable "value" is set to 2
    And 500 ms pass
    Then "input.out" is not a number
    And "change.out" is 0.0
    When the variable "divisor" is set to 1
    And 1000 ms pass
    Then "input.out" is 2.0
    And "change.out" is between 0.99 and 1.01
