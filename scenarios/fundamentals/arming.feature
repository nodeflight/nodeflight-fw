Feature: Arming gate

  @nffwfun-arm-1:1
  Scenario: The gate starts a permit when both switches were off and turn on one after the other
    Given the test case
      """
      begin sequence_case 0.1
      var pre_arm bool false
      var arm bool false
      var good bool true
      sch gating 3
      mod - sch_decim slow gating 1
      # Start condition and operation condition are always true
      mod gate arming_gate gating @pre_arm @arm @good @good
      mod permit arming_to_bool gating gate.out
      end sequence_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    Then "permit.out" is false
    When the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is true

  @nffwfun-arm-1:1
  Scenario: The gate starts no permit when both switches turn on together
    Given the test case
      """
      begin together_case 0.1
      var pre_arm bool false
      var arm bool false
      var good bool true
      sch gating 3
      mod - sch_decim slow gating 1
      mod gate arming_gate gating @pre_arm @arm @good @good
      mod permit arming_to_bool gating gate.out
      end together_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    And the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is true
    When the variable "arm" is set to false
    And the variable "pre_arm" is set to false
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is false

  @nffwfun-arm-1:1
  Scenario: The gate starts no permit when the second switch turns on first
    Given the test case
      """
      begin reverse_case 0.1
      var pre_arm bool false
      var arm bool false
      var good bool true
      sch gating 3
      mod - sch_decim slow gating 1
      mod gate arming_gate gating @pre_arm @arm @good @good
      mod permit arming_to_bool gating gate.out
      end reverse_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    And the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is true
    When the variable "arm" is set to false
    And the variable "pre_arm" is set to false
    And 100 ms pass
    And the variable "arm" is set to true
    And 10 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    Then "permit.out" is false

  @nffwfun-arm-1:1
  Scenario: The gate starts no permit from switches that were on since the start
    Given the test case
      """
      begin start_case 0.1
      var pre_arm bool true
      var arm bool true
      var good bool true
      sch gating 3
      mod - sch_decim slow gating 1
      mod gate arming_gate gating @pre_arm @arm @good @good
      mod permit arming_to_bool gating gate.out
      end start_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And 100 ms pass
    Then "permit.out" is false
    When the variable "arm" is set to false
    And the variable "pre_arm" is set to false
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    And the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is true

  @nffwfun-arm-2:1
  Scenario: The gate starts no permit when its start condition is false, also when it turns true later
    Given the test case
      """
      begin refusal_case 0.1
      var pre_arm bool false
      var arm bool false
      var throttle_low bool true
      var good bool true
      sch gating 3
      mod - sch_decim slow gating 1
      mod gate arming_gate gating @pre_arm @arm @throttle_low @good
      mod permit arming_to_bool gating gate.out
      # The same switches without the start condition: shows that the sequence was right
      mod other_gate arming_gate gating @pre_arm @arm @good @good
      mod other_permit arming_to_bool gating other_gate.out
      end refusal_case
      """
    And the device runs the test case
    And "permit.out" and "other_permit.out" are recorded in each run of "gating"
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    Then "permit.out" is false
    And "other_permit.out" is false
    When the variable "throttle_low" is set to false
    And the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is false
    And "other_permit.out" is true
    When the variable "throttle_low" is set to true
    And 100 ms pass
    Then "permit.out" is false
    And "other_permit.out" is true

  @nffwfun-arm-2:1
  Scenario: After a refused start, the gate needs the whole sequence again
    Given the test case
      """
      begin refused_case 0.1
      var pre_arm bool false
      var arm bool false
      var throttle_low bool true
      var good bool true
      sch gating 3
      mod - sch_decim slow gating 1
      mod gate arming_gate gating @pre_arm @arm @throttle_low @good
      mod permit arming_to_bool gating gate.out
      end refused_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    And the variable "throttle_low" is set to false
    And the variable "arm" is set to true
    And 100 ms pass
    And the variable "throttle_low" is set to true
    And 100 ms pass
    Then "permit.out" is false
    When the variable "arm" is set to false
    And 100 ms pass
    And the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is false
    When the variable "arm" is set to false
    And the variable "pre_arm" is set to false
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    And the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is true

  @nffwfun-arm-3:1 @nffwfun-arm-4:1
  Scenario: The gate ends its permit in the first run in which the operation condition is false
    Given the test case
      """
      begin condition_case 0.1
      var pre_arm bool false
      var arm bool false
      var link_ok bool true
      var good bool true
      sch gating 3
      mod - sch_decim slow gating 1
      mod gate arming_gate gating @pre_arm @arm @good @link_ok
      mod permit arming_to_bool gating gate.out
      end condition_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    And the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is true
    When the variable "link_ok" is set to false
    And 10 ms pass
    Then "permit.out" is false
    When the variable "link_ok" is set to true
    And 100 ms pass
    Then "permit.out" is false

  @nffwfun-arm-4:1
  Scenario: The second switch ends the permit, and does not start it again alone
    Given the test case
      """
      begin switch_case 0.1
      var pre_arm bool false
      var arm bool false
      var good bool true
      sch gating 3
      mod - sch_decim slow gating 1
      mod gate arming_gate gating @pre_arm @arm @good @good
      mod permit arming_to_bool gating gate.out
      end switch_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    And the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is true
    When the variable "arm" is set to false
    And 100 ms pass
    Then "permit.out" is false
    When the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is false

  @nffwfun-arm-4:1
  Scenario: The whole sequence starts a new permit after the end of the last one
    Given the test case
      """
      begin again_case 0.1
      var pre_arm bool false
      var arm bool false
      var good bool true
      sch gating 3
      mod - sch_decim slow gating 1
      mod gate arming_gate gating @pre_arm @arm @good @good
      mod permit arming_to_bool gating gate.out
      end again_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    And the variable "arm" is set to true
    And 100 ms pass
    And the variable "arm" is set to false
    And 100 ms pass
    Then "permit.out" is false
    When the variable "pre_arm" is set to false
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    And the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is true

  @nffwfun-arm-6:1
  Scenario: A node that starts a permit without the sequence writes a warning with its name to the log
    Given the test case
      """
      begin warning_case 0.1
      var off bool false
      sch running 3
      mod - sch_decim slow running 1
      mod always arming_always running
      mod direct arming_from_bool running @off
      mod gate arming_gate running @off @off @off @off
      end warning_case
      """
    And the device runs the test case
    Then the log has the line "[arming warning]: Permit at all times: always"
    And the log has the line "[arming warning]: Permit without sequence: direct"
    And the log has no line with ": gate"

  @nffwfun-arm-7:1
  Scenario: The start condition and the first switch do not end a permit
    Given the test case
      """
      begin start_inputs_case 0.1
      var pre_arm bool false
      var arm bool false
      var throttle_low bool true
      var good bool true
      sch gating 3
      mod - sch_decim slow gating 1
      mod gate arming_gate gating @pre_arm @arm @throttle_low @good
      mod permit arming_to_bool gating gate.out
      end start_inputs_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "gating"
    And 100 ms pass
    And the variable "pre_arm" is set to true
    And 100 ms pass
    And the variable "arm" is set to true
    And 100 ms pass
    Then "permit.out" is true
    When the variable "throttle_low" is set to false
    And 300 ms pass
    Then "permit.out" is true
    When the variable "pre_arm" is set to false
    And 300 ms pass
    Then "permit.out" is true
