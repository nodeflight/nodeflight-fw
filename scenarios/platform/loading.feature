Feature: Loading a configuration

  @nffwplt-load-4:1
  Scenario Outline: An error in the second of three stages stops this stage and the third one: <place>
    Given the test case
      """
      begin first 0.1
      var speed float 1
      sch early 3
      mod - sch_decim fast early 1
      mod count int_f early @speed
      end first
      <begin>
      sch middle 2
      mod - sch_decim fast middle 1
      mod copy int_f middle <input>
      <end>
      begin third 0.1
      sch late 1
      mod - sch_decim fast late 1
      end third
      """
    When the device loads the test case
    Then the load stops in line <line> of the test case with "<reason>"
    When "count.out" is recorded in each run of "early"
    And 100 ms pass
    Then "count.out" changed in each run
    And the schedule "middle" has not run
    And the schedule "late" has not run

    Examples:
      | place       | begin            | input     | end        | line | reason                |
      | first line  | begin second 9.0 | count.out | end second | 7    | Version 9.0, need 0.1 |
      | middle line | begin second 0.1 | @none     | end second | 10   | Unknown @none         |
      | last line   | begin second 0.1 | count.out | end other  | 11   | End other, open second |

  @nffwplt-load-6:1
  Scenario Outline: The report of an error has the file, the line and the reason: <error>
    Given the test case
      """
      begin errors 0.1
      var gain float 1
      sch control 3
      mod - sch_decim fast control 1
      <text>
      end errors
      """
    When the device loads the test case
    Then the load stops in line 5 of the test case with "<reason>"

    Examples:
      | error                      | text                            | reason              |
      | Unknown instruction        | node - sin_f control @gain      | Unknown instr node  |
      | Unknown type of node       | mod - sinus control @gain       | Unknown type sinus  |
      | Missing argument           | mod - sin_f control             | Args 3, need 4      |
      | Invalid number             | var limit float high            | Bad float high      |
      | Value outside of its range | mod - lowpass_f control @gain 0 | Bad cutoff, need > 0 |
      | Name that is in use        | var gain float 2                | Dup var gain        |
