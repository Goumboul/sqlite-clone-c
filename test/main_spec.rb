require 'open3'
require 'tmpdir'

describe 'database' do
  # Binary under test: ./db by default, DB_BIN overrides it (e.g. the ASan build).
  def db_binary
    ENV.fetch('DB_BIN', './db')
  end

  around do |example|
    Dir.mktmpdir do |dir|
      @db_file = File.join(dir, 'test.db')
      example.run
    end
  end

  def run_script(commands, db_file = @db_file)
    raw_output = nil
    IO.popen([db_binary, db_file], 'r+') do |pipe|
      commands.each do |command|
        pipe.puts command
      end

      pipe.close_write

      raw_output = pipe.gets(nil)
    end
    raw_output.split("\n")
  end

  ROW_SIZE = 4 + 33 + 256
  ROWS_PER_PAGE = 4096 / ROW_SIZE
  TABLE_MAX_ROWS = ROWS_PER_PAGE * 100

  it 'accepts a trailing semicolon and surrounding spaces' do
    result = run_script([
      '  insert 1 user1 person1@example.com;  ',
      'select ;',
      '.exit',
    ])
    expect(result).to match_array([
      'db > Executed.',
      'db > (1, user1, person1@example.com)',
      'Executed.',
      'db > ',
    ])
  end

  it 'inserts and retrieves a row' do
    result = run_script([
      'insert 1 user1 person1@example.com',
      'select',
      '.exit',
    ])
    expect(result).to match_array([
      'db > Executed.',
      'db > (1, user1, person1@example.com)',
      'Executed.',
      'db > ',
    ])
  end

  it 'prints error message when table is full' do
    script = (1..1500).map do |i|
      "insert #{i} user#{i} person#{i}@example.com"
    end
    script << '.exit'
    result = run_script(script)

    expect(result).to include('db > Error: Table full.')
    expect(result.grep(/out of bounds/)).to be_empty
  end

  it 'allows inserting strings that are the maximum length' do
    long_username = 'a' * 32
    long_email = 'a' * 255
    script = [
      "insert 1 #{long_username} #{long_email}",
      'select',
      '.exit',
    ]
    result = run_script(script)
    expect(result).to match_array([
      'db > Executed.',
      "db > (1, #{long_username}, #{long_email})",
      'Executed.',
      'db > ',
    ])
  end

  it 'prints error message if strings are too long' do
    long_username = 'a' * 33
    long_email = 'a' * 256
    script = [
      "insert 1 #{long_username} #{long_email}",
      'select',
      '.exit',
    ]
    result = run_script(script)
    expect(result).to match_array([
      'db > String is too long.',
      'db > Executed.',
      'db > ',
    ])
  end

  it 'keeps data after closing the connection' do
    result1 = run_script([
      'insert 1 user1 person1@example.com',
      '.exit',
    ])
    expect(result1).to match_array([
      'db > Executed.',
      'db > ',
    ])

    result2 = run_script([
      'select',
      '.exit',
    ])
    expect(result2).to match_array([
      'db > (1, user1, person1@example.com)',
      'Executed.',
      'db > ',
    ])
  end

  it 'keeps data when input ends without .exit' do
    result1 = run_script([
      'insert 1 user1 person1@example.com',
    ])
    expect(result1).to match_array([
      'db > Executed.',
      'db > Error reading input',
    ])

    result2 = run_script([
      'select',
      '.exit',
    ])
    expect(result2).to match_array([
      'db > (1, user1, person1@example.com)',
      'Executed.',
      'db > ',
    ])
  end

  it 'prints constants' do
    script = [
      '.constants',
      '.exit',
    ]
    result = run_script(script)

    expect(result).to match_array([
      'db > Constants:',
      'ROW_SIZE: 293',
      'COMMON_NODE_HEADER_SIZE: 6',
      'LEAF_NODE_HEADER_SIZE: 14',
      'LEAF_NODE_CELL_SIZE: 297',
      'LEAF_NODE_SPACE_FOR_CELLS: 4082',
      'LEAF_NODE_MAX_CELLS: 13',
      'db > ',
    ])
  end

  it 'allows printing out the structure of a one-node btree' do
    script = [3, 1, 2].map do |i|
      "insert #{i} user#{i} person#{i}@example.com"
    end
    script << '.btree'
    script << '.exit'
    result = run_script(script)

    expect(result).to match_array([
      'db > Executed.',
      'db > Executed.',
      'db > Executed.',
      'db > Tree:',
      '- leaf (size 3)',
      '  - 1',
      '  - 2',
      '  - 3',
      'db > ',
    ])
  end

  it 'allows printing out the structure of a 3-leaf-node btree' do
    script = (1..14).map do |i|
      "insert #{i} user#{i} person#{i}@example.com"
    end
    script << '.btree'
    script << 'insert 15 user15 person15@example.com'
    script << '.exit'
    result = run_script(script)

    expect(result[14...(result.length)]).to match_array([
      'db > Tree:',
      '- internal (size 1)',
      '  - leaf (size 7)',
      '    - 1',
      '    - 2',
      '    - 3',
      '    - 4',
      '    - 5',
      '    - 6',
      '    - 7',
      '  - key 7',
      '  - leaf (size 7)',
      '    - 8',
      '    - 9',
      '    - 10',
      '    - 11',
      '    - 12',
      '    - 13',
      '    - 14',
      'db > Executed.',
      'db > ',
    ])
  end

  it 'allows printing out the structure of a 4-leaf-node btree' do
    keys = [18, 7, 10, 29, 23, 4, 14, 30, 15, 26, 22, 19, 2, 1, 21, 11, 6,
            20, 5, 8, 9, 3, 12, 27, 17, 16, 13, 24, 25, 28]
    script = keys.map { |k| "insert #{k} user#{k} person#{k}@example.com" }
    script << '.btree'
    script << '.exit'
    result = run_script(script)

    expect(result.last(40)).to eq([
      'db > Tree:',
      '- internal (size 3)',
      '  - leaf (size 7)',
      *(1..7).map { |i| "    - #{i}" },
      '  - key 7',
      '  - leaf (size 8)',
      *(8..15).map { |i| "    - #{i}" },
      '  - key 15',
      '  - leaf (size 7)',
      *(16..22).map { |i| "    - #{i}" },
      '  - key 22',
      '  - leaf (size 8)',
      *(23..30).map { |i| "    - #{i}" },
      'db > ',
    ])
  end

  it 'allows printing out the structure of a 7-leaf-node btree' do
    keys = [58, 56, 8, 54, 77, 7, 25, 71, 13, 22, 53, 51, 59, 32, 36, 79,
            10, 33, 20, 4, 35, 76, 49, 24, 70, 48, 39, 15, 47, 30, 86, 31,
            68, 37, 66, 63, 40, 78, 19, 46, 14, 81, 72, 6, 50, 85, 67, 2,
            55, 69, 5, 65, 52, 1, 29, 9, 43, 75, 21, 82, 12, 18, 60, 44]
    script = keys.map { |k| "insert #{k} user#{k} person#{k}@example.com" }
    script << '.btree'
    script << '.exit'
    result = run_script(script)

    start = result.index('db > Tree:')
    expect(result[start..]).to eq([
      'db > Tree:',
      '- internal (size 1)',
      '  - internal (size 2)',
      '    - leaf (size 7)',
      *[1, 2, 4, 5, 6, 7, 8].map { |i| "      - #{i}" },
      '    - key 8',
      '    - leaf (size 11)',
      *[9, 10, 12, 13, 14, 15, 18, 19, 20, 21, 22].map { |i| "      - #{i}" },
      '    - key 22',
      '    - leaf (size 8)',
      *[24, 25, 29, 30, 31, 32, 33, 35].map { |i| "      - #{i}" },
      '  - key 35',
      '  - internal (size 3)',
      '    - leaf (size 12)',
      *[36, 37, 39, 40, 43, 44, 46, 47, 48, 49, 50, 51].map { |i| "      - #{i}" },
      '    - key 51',
      '    - leaf (size 11)',
      *[52, 53, 54, 55, 56, 58, 59, 60, 63, 65, 66].map { |i| "      - #{i}" },
      '    - key 66',
      '    - leaf (size 7)',
      *[67, 68, 69, 70, 71, 72, 75].map { |i| "      - #{i}" },
      '    - key 75',
      '    - leaf (size 8)',
      *[76, 77, 78, 79, 81, 82, 85, 86].map { |i| "      - #{i}" },
      'db > ',
    ])
  end

  it 'keeps every row in order after many random inserts' do
    keys = [485, 235, 136, 328, 206, 17, 447, 441, 453, 456, 391, 340, 233,
            326, 439, 15, 360, 356, 13, 109, 431, 298, 523, 336, 262, 84, 426,
            403, 224, 221, 94, 192, 122, 463, 316, 416, 434, 504, 465, 476,
            130, 254, 404, 273, 85, 423, 87, 72, 120, 12, 351, 124, 484, 73,
            357, 491, 3, 22, 442, 110, 231, 89, 299, 327, 250, 372, 227, 269,
            135, 60, 194, 300, 64, 409, 167, 133, 458, 157, 443, 359, 436, 427,
            464, 38, 483, 66, 275, 31, 201, 28, 239, 83, 450, 488, 305, 522,
            93, 102, 42, 144, 18, 346, 438, 290, 6, 329, 209, 283, 35, 197, 58,
            16, 479, 97, 161, 519, 142, 437, 303, 514, 92, 370, 225, 461, 67,
            279, 449, 448, 213, 457, 396, 264, 358, 296, 7, 46, 418, 480, 412,
            127, 288, 508, 469, 242, 478, 369, 291, 394, 43, 392, 249, 81, 451,
            57, 78, 24, 236, 342, 330, 287, 4, 374, 186, 123, 270, 263, 10, 159,
            32, 118, 381, 302, 271, 1, 467]
    script = keys.map { |k| "insert #{k} user#{k} person#{k}@example.com" }
    script << 'select'
    script << '.exit'
    result = run_script(script)

    rows = result.grep(/\(\d+, user\d+, person\d+@example\.com\)/)
    ids = rows.map { |row| row[/\((\d+),/, 1].to_i }
    expect(ids).to eq(keys.sort)
  end

  it 'selects every row across the leaves of a multi-level btree' do
    script = (1..15).map do |i|
      "insert #{i} user#{i} person#{i}@example.com"
    end
    script << 'select'
    script << '.exit'
    result = run_script(script)

    rows = result.grep(/\(\d+, user\d+, person\d+@example\.com\)/)
    ids = rows.map { |row| row[/\((\d+),/, 1].to_i }
    expect(ids).to eq((1..15).to_a)
  end

  it 'detects duplicate keys through a multi-level btree' do
    script = (1..15).map do |i|
      "insert #{i} user#{i} person#{i}@example.com"
    end
    script << 'insert 15 user15 person15@example.com'
    script << 'insert 3 user3 person3@example.com'
    script << '.exit'
    result = run_script(script)

    expect(result.count('db > Error: Duplicate key.')).to eq(2)
  end

  it 'prints an error message if there is a duplicate id' do
    script = [
      'insert 1 user1 person1@example.com',
      'insert 1 user1 person1@example.com',
      'select',
      '.exit',
    ]
    result = run_script(script)
    expect(result).to match_array([
      'db > Executed.',
      'db > Error: Duplicate key.',
      'db > (1, user1, person1@example.com)',
      'Executed.',
      'db > ',
    ])
  end

  it 'prints an error message if no database filename is given' do
    raw_output = IO.popen([db_binary], 'r+') do |pipe|
      pipe.close_write
      pipe.gets(nil)
    end
    expect(raw_output.split("\n")).to eq([
      'Must supply a database filename.',
    ])
  end

  it 'prints an error message if id is negative' do
    script = [
      'insert -1 cstack foo@bar.com',
      'select',
      '.exit',
    ]
    result = run_script(script)
    expect(result).to match_array([
      'db > ID must be positive.',
      'db > Executed.',
      'db > ',
    ])
  end

  it 'rejects an id with trailing non-numeric characters' do
    script = [
      'insert 12abc cstack foo@bar.com',
      'select',
      '.exit',
    ]
    result = run_script(script)
    expect(result).to match_array([
      'db > Syntax error. Could not parse statement.',
      'db > Executed.',
      'db > ',
    ])
  end

  it 'prints an error message if id is larger than UINT32_MAX' do
    script = [
      'insert 4294967296 cstack foo@bar.com',
      'select',
      '.exit',
    ]
    result = run_script(script)
    expect(result).to match_array([
      'db > ID is too large.',
      'db > Executed.',
      'db > ',
    ])
  end

  it 'rejects extra arguments in insert and inserts nothing' do
    result = run_script([
      'insert 1 user1 person1@example.com extra',
      'select',
      '.exit',
    ])
    expect(result).to match_array([
      'db > Syntax error. Could not parse statement.',
      'db > Executed.',
      'db > ',
    ])
  end

  describe 'disk failures' do
    before do
      skip '/dev/full is not available' unless File.exist?('/dev/full')
    end

    it 'reports a write error and exits non-zero on .exit' do
      stdout, stderr, status = Open3.capture3(db_binary, '/dev/full',
                                              stdin_data: "insert 1 user1 person1@example.com\n.exit\n")
      expect(stderr).to include('Error writing: No space left on device')
      expect(stdout).not_to include('Error reading input')
      expect(status.exitstatus).not_to eq(0)
    end

    it 'reports a write error and exits non-zero at end of input' do
      stdout, stderr, status = Open3.capture3(db_binary, '/dev/full',
                                              stdin_data: "insert 1 user1 person1@example.com\n")
      expect(stderr).to include('Error writing: No space left on device')
      expect(status.exitstatus).not_to eq(0)
    end
  end
end
