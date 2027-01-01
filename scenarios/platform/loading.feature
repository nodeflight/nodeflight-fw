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

  @nffwplt-load-7:1
  Scenario Outline: A stage for version <version> loads on a firmware of version 0.1
    Given the test case
      """
      begin versions <version>
      end versions
      """
    When the device loads the test case
    Then the load is complete

    Examples:
      | version |
      | 0.0     |
      | 0.1     |

  @nffwplt-load-7:1
  Scenario Outline: A stage for <newer> than that of the firmware is an error
    Given the test case
      """
      begin versions <version>
      end versions
      """
    When the device loads the test case
    Then the load stops in line 1 of the test case with "Version <version>, need 0.1"

    Examples:
      | newer                  | version |
      | a higher minor version | 0.2     |
      | a higher major version | 1.0     |
      | a higher one of both   | 1.1     |

  @nffwplt-sch-2:1
  Scenario: A schedule without a source is an error in its line
    Given the test case
      """
      begin no_source 0.1
      var one float 1
      sch control 3
      mod count int_f control @one
      end no_source
      """
    When the device loads the test case
    Then the load stops in line 3 of the test case with "No period control"

  @nffwplt-per-2:1
  Scenario Outline: A resource that is in use is an error: <second>
    Given the test case
      """
      begin resources 0.1
      sch control 3
      mod - sch_decim fast control 1
      per first host_pins pin_a01 pin_none
      mod - gpio_in first control none false
      <peripheral>
      mod - gpio_in <name> control none false
      end resources
      """
    When the device loads the test case
    Then the load stops in line 7 of the test case with "<reason>"

    Examples:
      | second                           | peripheral                                | name   | reason                    |
      | a second node for a peripheral   | # no other peripheral                     | first  | Peripheral busy host_pins |
      | a second peripheral with its pin | per second host_unusable pin_a01 pin_none | second | Resource busy pin_a01     |

  @nffwplt-load-2:1 @disk
  Scenario: The device loads each file that a loaded file names, and no other one
    Given the test case
      """
      begin first 0.1
      var one float 1
      var two float 2
      sch control 3
      mod - sch_decim fast control 1
      mod from_first add_f control @one
      end first
      inc /ext/second.nfnet
      """
    And the file "/ext/second.nfnet" has the text
      """
      inc /ext/third.nfnet
      """
    And the file "/ext/third.nfnet" has the text
      """
      begin third 0.1
      sch reading 2
      mod - sch_decim fast reading 1
      mod sum add_f reading from_first.out @two
      end third
      """
    And the file "/ext/unused.nfnet" has the text
      """
      A line that stops the load
      """
    When the device loads the test case
    Then the load is complete
    When "sum.out" is recorded in each run of "reading"
    And 100 ms pass
    Then "sum.out" is 3

  @nffwplt-id-1:1
  Scenario Outline: The configuration gets another identity with another <change>
    Given the test case
      """
      begin identity 0.1
      var gain float 1
      sch control 3
      mod - sch_decim fast control 1
      mod output add_f control @gain
      end identity
      """
    When the device loads the test case
    And the device loads the test case with "<new>" in place of "<old>"
    Then the identity of the configuration has changed

    Examples:
      | change         | old               | new                |
      | value          | gain float 1      | gain float 2       |
      | name of a node | mod output        | mod result         |
      | priority       | sch control 3     | sch control 2      |

  @nffwplt-id-1:1
  Scenario Outline: The configuration keeps its identity with another <change>
    Given the test case
      """
      # First version
      begin identity 0.1
      var gain float 1
      end identity
      """
    When the device loads the test case
    And the device loads the test case with "<new>" in place of "<old>"
    Then the identity of the configuration has not changed

    Examples:
      | change           | old              | new                 |
      | comment          | # First version  | # Second version    |
      | number of spaces | var gain float 1 | var  gain  float  1 |
