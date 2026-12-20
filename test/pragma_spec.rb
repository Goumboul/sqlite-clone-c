require 'digest'
require 'open3'
require 'tmpdir'

describe 'pragma' do
  # Binary under test: ./db by default, DB_BIN overrides it (e.g. the ASan build).
  def db_binary
    ENV.fetch('DB_BIN', './db')
  end

  PAGE_SIZE_BYTES = 4096
  LEAF_HEADER_BYTES = 14
  LEAF_CELL_BYTES = 297
  INTERNAL_HEADER_BYTES = 14
  INTERNAL_CELL_BYTES = 8
  NODE_INTERNAL = 0
  NODE_LEAF = 1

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

  # Builds one 4096-byte leaf page with the layout from src/btree/layout.h.
  # Only the keys are filled in: the integrity check never reads row bytes.
  def leaf_page(keys, is_root: false, next_leaf: 0)
    page = "\x00".b * PAGE_SIZE_BYTES
    page[0, 1] = [NODE_LEAF].pack('C')
    page[1, 1] = [is_root ? 1 : 0].pack('C')
    page[6, 4] = [keys.size].pack('V')
    page[10, 4] = [next_leaf].pack('V')
    keys.each_with_index do |key, i|
      page[LEAF_HEADER_BYTES + i * LEAF_CELL_BYTES, 4] = [key].pack('V')
    end
    page
  end

  # cells: [[child_page, key], ...]; right_child is the page after the last key.
  def internal_page(cells, right_child, is_root: false)
    page = "\x00".b * PAGE_SIZE_BYTES
    page[0, 1] = [NODE_INTERNAL].pack('C')
    page[1, 1] = [is_root ? 1 : 0].pack('C')
    page[6, 4] = [cells.size].pack('V')
    page[10, 4] = [right_child].pack('V')
    cells.each_with_index do |(child, key), i|
      offset = INTERNAL_HEADER_BYTES + i * INTERNAL_CELL_BYTES
      page[offset, 8] = [child, key].pack('VV')
    end
    page
  end

  # A valid two-level tree with four leaves, all at depth 2:
  #   page 0 (root)  keys: 7 | right child 2
  #   page 1         keys: 4 | right child 4
  #   page 2         keys: 12 | right child 6
  #   page 3 = [1..4], page 4 = [5..7], page 5 = [8..12], page 6 = [13..14]
  def valid_tree_pages
    [
      internal_page([[1, 7]], 2, is_root: true),
      internal_page([[3, 4]], 4),
      internal_page([[5, 12]], 6),
      leaf_page([1, 2, 3, 4]),
      leaf_page([5, 6, 7]),
      leaf_page([8, 9, 10, 11, 12]),
      leaf_page([13, 14]),
    ]
  end

  def write_db(pages)
    File.binwrite(@db_file, pages.join)
  end

  # Replaces 4 bytes at a byte offset of one page of a list of pages.
  def patch_u32(pages, page_num, offset, value)
    pages[page_num][offset, 4] = [value].pack('V')
    pages
  end

  def page_count_of_file
    File.size(@db_file) / PAGE_SIZE_BYTES
  end

  describe 'reading pragmas' do
    it 'prints the page size' do
      result = run_script(['pragma page_size;', '.exit'])
      expect(result).to eq([
        'db > 4096',
        'db > ',
      ])
    end

    it 'prints the page count of an empty database' do
      result = run_script(['pragma page_count;', '.exit'])
      expect(result).to eq([
        'db > 1',
        'db > ',
      ])
    end

    it 'prints the page count that matches the file on disk' do
      script = (1..30).map { |i| "insert #{i} user#{i} person#{i}@example.com" }
      run_script(script + ['.exit'])

      result = run_script(['pragma page_count;', '.exit'])
      expect(result).to eq([
        "db > #{page_count_of_file}",
        'db > ',
      ])
    end

    it 'prints the columns with their names, types and sizes in bytes' do
      result = run_script(['pragma table_info;', '.exit'])
      expect(result).to eq([
        'db > id|integer|4',
        'username|text|33',
        'email|text|256',
        'db > ',
      ])
    end

    it 'accepts a trailing semicolon and surrounding spaces' do
      result = run_script(['   pragma   page_size  ;  ', '.exit'])
      expect(result).to eq([
        'db > 4096',
        'db > ',
      ])
    end
  end

  describe 'errors' do
    it 'reports an unknown pragma name' do
      result = run_script(['pragma foo;', '.exit'])
      expect(result).to eq([
        'db > Unknown pragma: foo',
        'db > ',
      ])
    end

    it 'reports an unknown pragma name when writing it' do
      result = run_script(['pragma foo = 1;', '.exit'])
      expect(result).to eq([
        'db > Unknown pragma: foo',
        'db > ',
      ])
    end

    it 'reports a syntax error when the pragma name is missing' do
      result = run_script(['pragma;', '.exit'])
      expect(result).to eq([
        'db > Syntax error. Could not parse statement.',
        'db > ',
      ])
    end

    it 'reports a syntax error when the name has two words' do
      result = run_script(['pragma page_size extra;', '.exit'])
      expect(result).to eq([
        'db > Syntax error. Could not parse statement.',
        'db > ',
      ])
    end

    it 'reports that writing a pragma is not implemented yet' do
      result = run_script(['pragma page_size = 8192;', 'pragma page_size;', '.exit'])
      expect(result).to eq([
        'db > PRAGMA write is not implemented yet.',
        'db > 4096',
        'db > ',
      ])
    end
  end

  describe 'integrity_check' do
    it 'prints ok on an empty database' do
      result = run_script(['pragma integrity_check;', '.exit'])
      expect(result).to eq([
        'db > ok',
        'db > ',
      ])
    end

    it 'prints ok on a valid multi-level tree built by the binary' do
      keys = (1..300).to_a.shuffle(random: Random.new(42))
      run_script(keys.map { |i| "insert #{i} user#{i} person#{i}@example.com" } + ['.exit'])

      result = run_script(['pragma integrity_check;', '.exit'])
      expect(result.first).to eq('db > ok')
      expect(run_script(['.btree', '.exit']).join).to include('- internal (size')
    end

    it 'prints ok on a valid tree written by hand' do
      write_db(valid_tree_pages)

      result = run_script(['pragma integrity_check;', '.exit'])
      expect(result).to eq([
        'db > ok',
        'db > ',
      ])
    end

    it 'never changes the file' do
      write_db(valid_tree_pages)
      before = Digest::SHA256.file(@db_file).hexdigest

      run_script(['pragma integrity_check;', 'select', '.exit'])

      expect(Digest::SHA256.file(@db_file).hexdigest).to eq(before)
    end

    it 'reports a leaf with more cells than the node type allows' do
      pages = patch_u32(valid_tree_pages, 3, 6, 14)
      write_db(pages)

      result = run_script(['pragma integrity_check;', '.exit'])
      expect(result.join("\n")).to include('page 3: 14 cells, maximum is 13')
    end

    it 'reports keys that are not sorted inside a node' do
      pages = valid_tree_pages
      pages[5][LEAF_HEADER_BYTES, 4] = [9].pack('V')
      pages[5][LEAF_HEADER_BYTES + LEAF_CELL_BYTES, 4] = [8].pack('V')
      write_db(pages)

      result = run_script(['pragma integrity_check;', '.exit'])
      expect(result.join("\n")).to include('page 5: keys are not sorted')
    end

    it 'reports an internal key that does not match the max key of its child' do
      pages = patch_u32(valid_tree_pages, 0, 14 + 4, 5)
      write_db(pages)

      result = run_script(['pragma integrity_check;', '.exit'])
      expect(result.join("\n")).to include('page 0: key 5 does not match max key 7 of child page 1')
    end

    it 'reports a child page number that is not smaller than page_count' do
      pages = patch_u32(valid_tree_pages, 0, 10, 99)
      write_db(pages)

      result = run_script(['pragma integrity_check;', '.exit'])
      expect(result.join("\n")).to include('page 0: child page 99 is out of range (page_count is 7)')
    end

    it 'reports leaves at different depths' do
      pages = patch_u32(valid_tree_pages, 0, 10, 6)
      write_db(pages)

      result = run_script(['pragma integrity_check;', '.exit'])
      expect(result.join("\n")).to include('page 6: leaf at depth 1, expected depth 2')
    end

    it 'reports an unknown node type' do
      pages = valid_tree_pages
      pages[3][0, 1] = [7].pack('C')
      write_db(pages)

      result = run_script(['pragma integrity_check;', '.exit'])
      expect(result.join("\n")).to include('page 3: unknown node type 7')
    end

    it 'reports a page reached twice instead of looping forever' do
      pages = patch_u32(valid_tree_pages, 0, 10, 0)
      write_db(pages)

      result = run_script(['pragma integrity_check;', '.exit'])
      expect(result.join("\n")).to include('page 0: child page 0 is reached twice')
    end
  end
end
