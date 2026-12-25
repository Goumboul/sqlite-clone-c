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
      expect(conn.exec('select').cmd_status).to eq('SELECT 0')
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

  describe 'simple query' do
    def pg_connect(port)
      PG.connect(host: '127.0.0.1', port: port, user: 'tester', dbname: 'test',
                 sslmode: 'disable', gssencmode: 'disable')
    end

    def with_server
      port = free_port
      log = File.join(@dir, 'server.log')
      pid = spawn_server(port, log)
      connect(port).close
      begin
        yield port, log
      ensure
        stop(pid)
      end
    end

    def with_pg
      with_server do |port, log|
        conn = pg_connect(port)
        begin
          yield conn, port, log
        ensure
          conn.close
        end
      end
    end

    def frame(type, payload)
      [type].pack('a') + [payload.bytesize + 4].pack('N') + payload.b
    end

    def read_message(socket)
      type = socket.read(1)
      length = socket.read(4).unpack1('N')
      [type, socket.read(length - 4)]
    end

    # Raw startup handshake; returns the socket once ReadyForQuery arrived.
    def open_session(port)
      body = [196608].pack('N') + "user\0lucca\0\0".b
      socket = connect(port)
      socket.write([body.bytesize + 4].pack('N') + body)
      loop do
        type, = read_message(socket)
        break socket if type == 'Z'
      end
    end

    it 'returns no rows and the column names for select on an empty table' do
      with_pg do |conn, _port, _log|
        result = conn.exec('select')
        expect(result.ntuples).to eq(0)
        expect(result.fields).to eq(%w[id username email])
        expect(result.cmd_status).to eq('SELECT 0')
      end
    end

    it 'returns every row in key order across several leaves' do
      with_pg do |conn, _port, _log|
        100.times do |i|
          expect(conn.exec("insert #{i + 1} user#{i} user#{i}@example.com").cmd_status)
            .to eq('INSERT 0 1')
        end
        result = conn.exec('select')
        expect(result.column_values(0)).to eq((1..100).map(&:to_s))
        expect(result.getvalue(99, 1)).to eq('user99')
        expect(result.cmd_status).to eq('SELECT 100')
      end
    end

    it 'sends id as int8 above 2^31 and the other columns as text' do
      with_pg do |conn, _port, _log|
        conn.exec('insert 2147483648 low low@example.com')
        conn.exec('insert 4294967295 max max@example.com')
        result = conn.exec('select')
        expect(result.column_values(0)).to eq(%w[2147483648 4294967295])
        expect(result.ftype(0)).to eq(20)
        expect(result.ftype(1)).to eq(25)
        expect(result.ftype(2)).to eq(25)
      end
    end

    it 'reports a duplicate key with 23505 and keeps the connection usable' do
      with_pg do |conn, _port, _log|
        conn.exec('insert 1 a a@example.com')
        expect { conn.exec('insert 1 b b@example.com') }.to raise_error(PG::UniqueViolation)
        result = conn.exec('select')
        expect(result.ntuples).to eq(1)
        expect(result.getvalue(0, 1)).to eq('a')
      end
    end

    it 'reports a syntax error with 42601 and keeps the connection usable' do
      with_pg do |conn, _port, _log|
        expect { conn.exec('bogus') }.to raise_error(PG::SyntaxError)
        expect(conn.exec('select').cmd_status).to eq('SELECT 0')
      end
    end

    it 'reports a too long username with 22001' do
      with_pg do |conn, _port, _log|
        expect { conn.exec("insert 1 #{'u' * 33} a@example.com") }
          .to raise_error(PG::StringDataRightTruncation)
      end
    end

    it 'reports a negative id with 22003' do
      with_pg do |conn, _port, _log|
        expect { conn.exec('insert -1 a a@example.com') }
          .to raise_error(PG::NumericValueOutOfRange)
      end
    end

    it 'answers an empty query with EmptyQueryResponse' do
      with_pg do |conn, _port, _log|
        expect(conn.exec('').result_status).to eq(PG::PGRES_EMPTY_QUERY)
      end
    end

    it 'refuses pragma with 0A000 and keeps the connection usable' do
      with_pg do |conn, _port, _log|
        expect { conn.exec('pragma page_size') }.to raise_error(PG::FeatureNotSupported)
        expect(conn.exec('select').cmd_status).to eq('SELECT 0')
      end
    end

    it 'refuses the extended protocol with 0A000 and recovers at Sync' do
      with_pg do |conn, _port, _log|
        expect { conn.exec_params('select', []) }.to raise_error(PG::FeatureNotSupported)
        expect(conn.exec('select').cmd_status).to eq('SELECT 0')
      end
    end

    it 'rejects a Query message without a final NUL with 08P01' do
      with_server do |port, _log|
        socket = open_session(port)
        socket.write(frame('Q', 'select'))
        type, body = read_message(socket)
        expect(type).to eq('E')
        expect(body).to include("C08P01\0")
        expect(read_message(socket)[0]).to eq('Z')
        socket.close
      end
    end

    it 'rejects a Query message with an embedded NUL with 08P01' do
      with_server do |port, _log|
        socket = open_session(port)
        socket.write(frame('Q', "se\0lect\0"))
        type, body = read_message(socket)
        expect(type).to eq('E')
        expect(body).to include("C08P01\0")
        expect(read_message(socket)[0]).to eq('Z')
        socket.close
      end
    end

    it 'survives a client that disconnects during a select' do
      with_server do |port, log|
        conn = pg_connect(port)
        200.times { |i| conn.exec("insert #{i + 1} user#{i} user#{i}@example.com") }
        conn.close

        socket = open_session(port)
        socket.write(frame('Q', "select\0"))
        sleep 0.1
        socket.setsockopt(Socket::SOL_SOCKET, Socket::SO_LINGER, [1, 0].pack('ii'))
        socket.close

        conn = pg_connect(port)
        expect(conn.exec('select').ntuples).to eq(200)
        conn.close
      end
    end
  end

  describe 'shutdown' do
    def pg_connect(port)
      PG.connect(host: '127.0.0.1', port: port, user: 'tester', dbname: 'test',
                 sslmode: 'disable', gssencmode: 'disable')
    end

    def stop_with(pid, signal)
      Process.kill(signal, pid)
      Process.wait2(pid)[1]
    end

    # Inserts one row, stops the server with `signal`, starts it again on the
    # same file and returns the exit status and the rows that come back.
    def insert_then_restart(signal)
      log = File.join(@dir, 'server.log')
      port = free_port
      pid = spawn_server(port, log)
      connect(port).close
      conn = pg_connect(port)
      conn.exec('insert 1 lucca lucca@example.com')
      conn.close
      status = stop_with(pid, signal)

      port = free_port
      pid = spawn_server(port, log)
      begin
        connect(port).close
        conn = pg_connect(port)
        ntuples = conn.exec('select').ntuples
        conn.close
      ensure
        stop(pid)
      end
      [status, ntuples]
    end

    %w[TERM HUP].each do |signal|
      it "saves the data and exits 0 on SIG#{signal}" do
        status, ntuples = insert_then_restart(signal)
        expect(status.exitstatus).to eq(0)
        expect(ntuples).to eq(1)
      end
    end
  end
end
