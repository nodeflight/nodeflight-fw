Feature: Recorder

  @nffwmgt-rec-1:1 @disk
  Scenario: The recorder records while its condition is true, and only then
    Given the test case
      """
      begin recorder_case 0.1
      var keep bool false
      var speed float 1000
      sch control 3
      mod - sch_decim fast control 1
      # Milliseconds since the start
      mod uptime int_f control @speed
      mod flight recorder control ext 1 4096 1 @keep
      mod - rec_f flight uptime.out
      end recorder_case
      """
    And the device runs the test case
    And "uptime.out" is recorded in each run of "control"
    And 100 ms pass
    Then "uptime.out" is 100
    When the variable "keep" is set to true
    And 50 ms pass
    And the variable "keep" is set to false
    And 100 ms pass
    Then "uptime.out" is 250
    And the log has the line "recorded /ext/rec/00001.nfrec: 50 samples, 0 dropped"
    And the recording "/ext/rec/00001.nfrec" has each value of "uptime.out" from 101 to 150

  @nffwmgt-rec-1:1 @disk
  Scenario: Without a condition, the recorder records from the start on
    Given the test case
      """
      begin always_case 0.1
      var speed float 1000
      sch control 3
      mod - sch_decim fast control 1
      # Milliseconds since the start
      mod uptime int_f control @speed
      mod flight recorder control ext 1 4096 1 -
      mod - rec_f flight uptime.out
      end always_case
      """
    And the device runs the test case
    And "uptime.out" is recorded in each run of "control"
    When 1000 ms pass
    Then the recording "/ext/rec/00001.nfrec" starts with each value of "uptime.out" from 1 to 900

  @nffwmgt-rec-2:1 @disk
  Scenario: Each recording gets a new file, also after a restart
    Given the test case
      """
      begin files_case 0.1
      var keep bool false
      var speed float 1000
      sch control 3
      mod - sch_decim fast control 1
      # Milliseconds since the start
      mod uptime int_f control @speed
      mod flight recorder control ext 1 4096 1 @keep
      mod - rec_f flight uptime.out
      end files_case
      """
    And the device runs the test case
    And "uptime.out" is recorded in each run of "control"
    And the variable "keep" is set to true
    And 10 ms pass
    And the variable "keep" is set to false
    And 10 ms pass
    Then the log has the line "recorded /ext/rec/00001.nfrec: 10 samples, 0 dropped"
    When the variable "keep" is set to true
    And 20 ms pass
    And the variable "keep" is set to false
    And 10 ms pass
    Then the log has the line "recorded /ext/rec/00002.nfrec: 20 samples, 0 dropped"
    When the device restarts
    And "uptime.out" is recorded in each run of "control"
    And the variable "keep" is set to true
    And 30 ms pass
    And the variable "keep" is set to false
    And 10 ms pass
    Then the log has the line "recorded /ext/rec/00003.nfrec: 30 samples, 0 dropped"
    And the recording "/ext/rec/00001.nfrec" has each value of "uptime.out" from 1 to 10
    And the recording "/ext/rec/00002.nfrec" has each value of "uptime.out" from 21 to 40
    And the recording "/ext/rec/00003.nfrec" has each value of "uptime.out" from 1 to 30

  @nffwmgt-file-3:1 @disk
  Scenario: A host cannot remove a recording while it is written
    Given the test case
      """
      begin protected_case 0.1
      var keep bool false
      var speed float 1000
      sch control 3
      mod - sch_decim fast control 1
      # Milliseconds since the start
      mod uptime int_f control @speed
      mod flight recorder control ext 1 4096 1 @keep
      mod - rec_f flight uptime.out
      end protected_case
      """
    And the device runs the test case
    And "uptime.out" is recorded in each run of "control"
    When the variable "keep" is set to true
    And 50 ms pass
    Then the device refuses to remove the file "/ext/rec/00001.nfrec"
    When the variable "keep" is set to false
    And 10 ms pass
    Then the log has the line "recorded /ext/rec/00001.nfrec: 50 samples, 0 dropped"
    And the recording "/ext/rec/00001.nfrec" has each value of "uptime.out" from 1 to 50
    And the file "/ext/rec/00001.nfrec" is removed
