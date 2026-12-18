library ieee;
use ieee.std_logic_1164.all;

entity custom_leds is
    port (
        clk              : in  std_logic;                       -- clock.clk
        reset            : in  std_logic;                       -- reset.reset

        -- Memory mapped read/write slave interface
        avs_s0_address   : in  std_logic;                       -- avs_s0.address
        avs_s0_read      : in  std_logic;                       -- avs_s0.read
        avs_s0_write     : in  std_logic;                       -- avs_s0.write
        avs_s0_readdata  : out std_logic_vector(31 downto 0);   -- avs_s0.readdata
        avs_s0_writedata : in  std_logic_vector(31 downto 0);   -- avs_s0.writedata

        -- The LED outputs
        leds             : out std_logic_vector(7 downto 0)
    );
end entity custom_leds;

architecture rtl of custom_leds is
    -- Internal copy of the output, so it can be read (VHDL-93 compatible)
    signal leds_reg : std_logic_vector(7 downto 0);
begin

    leds <= leds_reg;

    -- Read operations performed on the Avalon-MM Slave interface
    process (avs_s0_read, avs_s0_address, leds_reg)
    begin
        if avs_s0_read = '1' then
            case avs_s0_address is
                when '0'    => avs_s0_readdata <= x"000000" & leds_reg;
                when others => avs_s0_readdata <= (others => 'X');
            end case;
        else
            avs_s0_readdata <= (others => 'X');
        end if;
    end process;

    -- Write operations performed on the Avalon-MM Slave interface
    process (clk)
    begin
        if rising_edge(clk) then
            if reset = '1' then
                leds_reg <= (others => '0');
            elsif avs_s0_write = '1' then
                case avs_s0_address is
                    when '0'    => leds_reg <= avs_s0_writedata(7 downto 0);
                    when others => leds_reg <= leds_reg;
                end case;
            end if;
        end if;
    end process;

end architecture rtl;
