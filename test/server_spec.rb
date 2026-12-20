require 'pg'
require 'socket'
require 'tmpdir'

describe 'server' do
  # Binary under test: ./db by default, DB_BIN overrides it (e.g. the ASan build).
  def db_binary
    ENV.fetch('DB_BIN', './db')
  end

  around do |example|
    Dir.mktmpdir do |dir|
      @dir = dir
      example.run
    end
  end

  def free_port
    server = TCPServer.new('127.0.0.1', 0)
    port = server.addr[1]
    server.close
    port
  end

  def connect(port)
    deadline = Time.now + 5
    begin
      TCPSocket.new('127.0.0.1', port)
    rescue Errno::ECONNREFUSED
      raise if Time.now > deadline
      sleep 0.05
      retry
    end
  end

  def wait_for(log, text)
    deadline = Time.now + 5
    until File.read(log).include?(text)
      raise "timeout waiting for #{text.inspect}" if Time.now > deadline
      sleep 0.05
    end
  end

  def spawn_server(port, log)
    Process.spawn(db_binary, '--serve', port.to_s, File.join(@dir, 'test.db'),
                  err: log, out: File::NULL)
  end

  def stop(pid)
    Process.kill('INT', pid)
    Process.wait2(pid)[1]
  rescue Errno::ESRCH, Errno::ECHILD
    nil
  end

  def ssl_request
    [8, 80877103].pack('N2')
  end

  it 'answers an SSLRequest with N and stops on SIGINT' do
    port = free_port
    log = File.join(@dir, 'server.log')
    pid = spawn_server(port, log)
    status = nil
    begin
      socket = connect(port)
      socket.write(ssl_request)
      reply = socket.read(1)
      socket.close
      wait_for(log, 'client disconnected')
    ensure
      status = stop(pid)
    end

    expect(reply).to eq('N')
    expect(status.exitstatus).to eq(0)
  end

  it 'accepts a new client after the previous one disconnects' do
    port = free_port
    log = File.join(@dir, 'server.log')
    pid = spawn_server(port, log)
    begin
      connect(port).close
      wait_for(log, 'client disconnected')
      second = connect(port)
      second.write(ssl_request)
      expect(second.read(1)).to eq('N')
      second.close
      wait_for(log, 'client disconnected')
    ensure
      stop(pid)
    end

    expect(File.read(log).scan('client connected').size).to eq(2)
  end

  it 'rejects an unsupported protocol version with an error and closes' do
    port = free_port
    log = File.join(@dir, 'server.log')
    pid = spawn_server(port, log)
    begin
      socket = connect(port)
      socket.write([8, 131072].pack('N2'))
      reply = socket.read(1)
      socket.close
      wait_for(log, 'client disconnected')
    ensure
      stop(pid)
    end

    expect(reply).to eq('E')
  end

  it 'completes the startup handshake with the pg gem' do
    port = free_port
    log = File.join(@dir, 'server.log')
    pid = spawn_server(port, log)
    conn = nil
    begin
      connect(port).close
      conn = PG.connect(host: '127.0.0.1', port: port, user: 'tester',
                        dbname: 'test', sslmode: 'disable', gssencmode: 'disable')
      expect(conn.parameter_status('server_version')).to eq('14.0 (sqlite-clone-c)')
      expect { conn.exec('select') }.to raise_error(PG::FeatureNotSupported)
    ensure
      conn&.close
      stop(pid)
    end
  end

  it 'rejects an invalid port' do
    output = IO.popen([db_binary, '--serve', 'abc', File.join(@dir, 'test.db')], &:read)
    expect(output).to eq("Invalid port: 'abc'.\n")
  end

  describe 'startup message' do
    def startup_packet(parameters)
      body = [196608].pack('N') + parameters.b
      [body.bytesize + 4].pack('N') + body
    end

    def startup_reply(port, parameters)
      socket = connect(port)
      socket.write(startup_packet(parameters))
      type = socket.read(1)
      body = ''.b
      if type && type != 'N'
        length = socket.read(4).unpack1('N')
        body = socket.read(length - 4)
      end
      socket.close
      [type, body]
    end

    def with_server
      port = free_port
      log = File.join(@dir, 'server.log')
      pid = spawn_server(port, log)
      begin
        connect(port).close
        wait_for(log, 'client disconnected')
        yield port, log
      ensure
        stop(pid)
      end
    end

    def expect_rejected(port, parameters, sqlstate)
      type, body = startup_reply(port, parameters)
      expect(type).to eq('E')
      expect(body).to include("C#{sqlstate}\0")
      expect(startup_reply(port, "user\0after\0\0")[0]).to eq('R')
    end

    it 'accepts a normal startup and logs user and database' do
      with_server do |port, log|
        type, = startup_reply(port, "user\0lucca\0database\0test\0\0")
        expect(type).to eq('R')
        wait_for(log, 'user=lucca database=test')
      end
    end

    it 'uses user as database when database is absent' do
      with_server do |port, log|
        expect(startup_reply(port, "user\0lucca\0\0")[0]).to eq('R')
        wait_for(log, 'user=lucca database=lucca')
      end
    end

    it 'rejects a startup without user with SQLSTATE 28000' do
      with_server do |port, _log|
        expect_rejected(port, "database\0test\0\0", '28000')
      end
    end

    it 'rejects an empty parameter list with SQLSTATE 28000' do
      with_server do |port, _log|
        expect_rejected(port, "\0", '28000')
      end
    end

    it 'rejects a missing final NUL with SQLSTATE 08P01' do
      with_server do |port, _log|
        expect_rejected(port, "user\0lucca\0", '08P01')
      end
    end

    it 'rejects a name without value with SQLSTATE 08P01' do
      with_server do |port, _log|
        expect_rejected(port, "user\0lucca\0database\0", '08P01')
      end
    end

    it 'rejects an empty parameter area with SQLSTATE 08P01' do
      with_server do |port, _log|
        expect_rejected(port, '', '08P01')
      end
    end

    it 'accepts a 63 character user and rejects a 64 character user' do
      with_server do |port, log|
        name63 = 'a' * 63
        expect(startup_reply(port, "user\0#{name63}\0\0")[0]).to eq('R')
        wait_for(log, "user=#{name63} database=#{name63}")
        expect_rejected(port, "user\0#{'a' * 64}\0\0", '08P01')
      end
    end

    it 'rejects a 64 character database with SQLSTATE 08P01' do
      with_server do |port, _log|
        expect_rejected(port, "user\0lucca\0database\0#{'d' * 64}\0\0", '08P01')
      end
    end

    it 'ignores unknown parameters' do
      with_server do |port, log|
        expect(startup_reply(port, "foo\0bar\0user\0lucca\0\0")[0]).to eq('R')
        wait_for(log, 'user=lucca database=lucca')
      end
    end

    it 'rejects bytes after the end of the parameter list with SQLSTATE 08P01' do
      with_server do |port, _log|
        expect_rejected(port, "user\0lucca\0\0XX", '08P01')
      end
    end
  end
end
