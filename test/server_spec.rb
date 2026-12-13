require 'pg'
require 'socket'
require 'tmpdir'

describe 'server' do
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
    Process.spawn('./db', '--serve', port.to_s, File.join(@dir, 'test.db'),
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
    output = IO.popen(['./db', '--serve', 'abc', File.join(@dir, 'test.db')], &:read)
    expect(output).to eq("Invalid port: 'abc'.\n")
  end
end
