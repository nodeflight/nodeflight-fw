Feature: Permit

  @nffwlib-age-1:1
  Scenario: A permit expires 200 ms after its last renewal
    Given the test case
      """
      begin expiry_case 0.1
      sch reading 3
      mod - sch_decim slow reading 1
      # Renews the permit at 490 ms, and the next time at 990 ms
      sch renewing 3
      mod - sch_decim slow renewing 50
      mod source arming_always renewing
      mod permit arming_to_bool reading source.out
      end expiry_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "reading"
    And 690 ms pass
    Then "permit.out" is true
    When 10 ms pass
    Then "permit.out" is false

  @nffwlib-age-2:1
  Scenario: A permit that its source ends is invalid at once, until the source renews it
    Given the test case
      """
      begin end_case 0.1
      var permitted bool true
      sch reading 3
      mod - sch_decim slow reading 1
      mod source arming_from_bool reading @permitted
      mod permit arming_to_bool reading source.out
      end end_case
      """
    And the device runs the test case
    And "permit.out" is recorded in each run of "reading"
    And 100 ms pass
    Then "permit.out" is true
    When the variable "permitted" is set to false
    And 10 ms pass
    Then "permit.out" is false
    When the variable "permitted" is set to true
    And 10 ms pass
    Then "permit.out" is true
