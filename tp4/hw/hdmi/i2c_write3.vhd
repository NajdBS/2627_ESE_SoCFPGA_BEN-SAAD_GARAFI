library ieee;
use ieee.std_logic_1164.all;

entity i2c_write3 is
    generic (
        CLK_FREQ : positive := 50_000_000;
        I2C_FREQ : positive := 100_000
    );
    port (
        clk     : in    std_logic;
        reset_n : in    std_logic;
        start   : in    std_logic;
        frame   : in    std_logic_vector(23 downto 0);
        busy    : out   std_logic;
        done    : out   std_logic;
        nack    : out   std_logic;
        i2c_scl : inout std_logic;
        i2c_sda : inout std_logic
    );
end entity;

architecture rtl of i2c_write3 is
    constant DIV : positive := CLK_FREQ / (I2C_FREQ * 4);
    type state_t is (S_IDLE, S_START, S_BIT, S_ACK, S_STOP);

    signal state    : state_t := S_IDLE;
    signal tick_cnt : natural range 0 to DIV - 1 := 0;
    signal phase    : natural range 0 to 3 := 0;
    signal byte_cnt : natural range 0 to 2 := 0;
    signal bit_cnt  : natural range 0 to 7 := 7;
    signal shreg    : std_logic_vector(23 downto 0) := (others => '0');
    signal scl_low  : std_logic := '0';
    signal sda_low  : std_logic := '0';
    signal nack_r   : std_logic := '0';
begin
    i2c_scl <= '0' when scl_low = '1' else 'Z';
    i2c_sda <= '0' when sda_low = '1' else 'Z';
    busy    <= '0' when state = S_IDLE else '1';
    nack    <= nack_r;

    process (clk, reset_n)
    begin
        if reset_n = '0' then
            state    <= S_IDLE;
            tick_cnt <= 0;
            phase    <= 0;
            byte_cnt <= 0;
            bit_cnt  <= 7;
            shreg    <= (others => '0');
            scl_low  <= '0';
            sda_low  <= '0';
            nack_r   <= '0';
            done     <= '0';
        elsif rising_edge(clk) then
            done <= '0';

            if state = S_IDLE then
                scl_low <= '0';
                sda_low <= '0';
                if start = '1' then
                    shreg    <= frame;
                    byte_cnt <= 0;
                    bit_cnt  <= 7;
                    nack_r   <= '0';
                    phase    <= 0;
                    tick_cnt <= 0;
                    state    <= S_START;
                end if;
            elsif tick_cnt < DIV - 1 then
                tick_cnt <= tick_cnt + 1;
            else
                tick_cnt <= 0;
                case state is
                    when S_START =>
                        case phase is
                            when 0 => scl_low <= '0'; sda_low <= '0'; phase <= 1;
                            when 1 => scl_low <= '0'; sda_low <= '1'; phase <= 2;
                            when 2 => scl_low <= '1'; sda_low <= '1'; phase <= 3;
                            when 3 =>
                                scl_low <= '1';
                                sda_low <= not shreg(23);
                                phase   <= 0;
                                state   <= S_BIT;
                        end case;

                    when S_BIT =>
                        case phase is
                            when 0 => scl_low <= '1'; sda_low <= not shreg(23); phase <= 1;
                            when 1 => scl_low <= '0'; phase <= 2;
                            when 2 => scl_low <= '0'; phase <= 3;
                            when 3 =>
                                scl_low <= '1';
                                shreg   <= shreg(22 downto 0) & '0';
                                phase   <= 0;
                                if bit_cnt = 0 then
                                    sda_low <= '0';
                                    state   <= S_ACK;
                                else
                                    bit_cnt <= bit_cnt - 1;
                                end if;
                        end case;

                    when S_ACK =>
                        case phase is
                            when 0 => scl_low <= '1'; sda_low <= '0'; phase <= 1;
                            when 1 => scl_low <= '0'; phase <= 2;
                            when 2 =>
                                scl_low <= '0';
                                if i2c_sda /= '0' then
                                    nack_r <= '1';
                                end if;
                                phase <= 3;
                            when 3 =>
                                scl_low <= '1';
                                phase   <= 0;
                                if byte_cnt = 2 then
                                    sda_low <= '1';
                                    state   <= S_STOP;
                                else
                                    byte_cnt <= byte_cnt + 1;
                                    bit_cnt  <= 7;
                                    state    <= S_BIT;
                                end if;
                        end case;

                    when S_STOP =>
                        case phase is
                            when 0 => scl_low <= '1'; sda_low <= '1'; phase <= 1;
                            when 1 => scl_low <= '0'; sda_low <= '1'; phase <= 2;
                            when 2 => scl_low <= '0'; sda_low <= '0'; phase <= 3;
                            when 3 =>
                                done  <= '1';
                                state <= S_IDLE;
                        end case;

                    when others =>
                        state <= S_IDLE;
                end case;
            end if;
        end if;
    end process;
end architecture;
