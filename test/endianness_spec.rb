require 'tmpdir'

# The file format stores integers little-endian, whatever the machine.
# Leaf layout (src/btree/layout.h): the root leaf's first cell has its key at
# offset 14 and its row at offset 18, where the row's id is the first field.
describe 'on-disk integer encoding' do
  KEY_OFFSET = 14
  ROW_ID_OFFSET = 18

  def db_binary
    ENV.fetch('DB_BIN', './db')
  end

  around do |example|
    Dir.mktmpdir do |dir|
      @db_file = File.join(dir, 'endian.db')
      example.run
    end
  end

  def run_script(commands)
    raw_output = nil
    IO.popen([db_binary, @db_file], 'r+') do |pipe|
      commands.each { |command| pipe.puts command }
      pipe.close_write
      raw_output = pipe.gets(nil)
    end
    raw_output.split("\n")
  end

  def bytes_at(offset, length = 4)
    File.binread(@db_file, length, offset)
  end

  it 'writes 0x01020304 as the bytes 04 03 02 01, low byte first' do
    run_script(['insert 16909060 user a@x', '.exit'])

    expect(bytes_at(KEY_OFFSET)).to eq("\x04\x03\x02\x01".b)
    expect(bytes_at(ROW_ID_OFFSET)).to eq("\x04\x03\x02\x01".b)
  end

  it 'writes an id with the high bit set (0x80000001) without sign extension problems' do
    result = run_script(['insert 2147483649 user a@x', 'select', '.exit'])

    expect(bytes_at(KEY_OFFSET)).to eq("\x01\x00\x00\x80".b)
    expect(bytes_at(ROW_ID_OFFSET)).to eq("\x01\x00\x00\x80".b)
    expect(result).to include('db > (2147483649, user, a@x)')
  end
end
