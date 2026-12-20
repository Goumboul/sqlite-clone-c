# Format compatibility: a database created by the binary at commit a497d7b
# (before the unaligned-access fix) must still be read by the current binary,
# and rewriting it must not change a single byte.
#
# The fixture was generated with a fixed seed (Random.new(7)) by:
#
#   ruby -e 'puts (1..60).to_a.shuffle(random: Random.new(7)).map { |i| "insert #{i} user#{i} person#{i}@example.com" }; puts ".exit"' \
#     | ./db test/fixtures/legacy-multilevel.db
#
# Do not regenerate it with the new binary: the point is that it comes from the old one.
require 'digest'
require 'tmpdir'
require 'fileutils'

describe 'compatibility with a database created before the alignment fix' do
  FIXTURE = File.expand_path('fixtures/legacy-multilevel.db', __dir__)

  def db_binary
    ENV.fetch('DB_BIN', './db')
  end

  around do |example|
    Dir.mktmpdir do |dir|
      @db_file = File.join(dir, 'legacy.db')
      FileUtils.cp(FIXTURE, @db_file)
      example.run
    end
  end

  def run_script(commands, db_file = @db_file)
    raw_output = nil
    IO.popen([db_binary, db_file], 'r+') do |pipe|
      commands.each { |command| pipe.puts command }
      pipe.close_write
      raw_output = pipe.gets(nil)
    end
    raw_output.split("\n")
  end

  it 'reads every row of the legacy database in key order' do
    result = run_script(['select', '.exit'])
    ids = result.filter_map { |line| line[/\((\d+), user\d+/, 1]&.to_i }

    expect(ids).to eq((1..60).to_a)
  end

  it 'passes integrity_check on the legacy database' do
    result = run_script(['pragma integrity_check', '.exit'])

    expect(result).to eq([
      'db > ok',
      'db > ',
    ])
  end

  it 'rewrites the legacy file byte for byte' do
    before = Digest::SHA256.file(FIXTURE).hexdigest

    run_script(['select', 'pragma integrity_check', '.exit'])

    expect(Digest::SHA256.file(@db_file).hexdigest).to eq(before)
  end
end
